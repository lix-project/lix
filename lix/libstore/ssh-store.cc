#include "lix/libstore/ssh-store.hh"
#include "lix/libstore/store-api.hh"
#include "lix/libstore/remote-store.hh"
#include "lix/libstore/remote-store-connection.hh"
#include "lix/libstore/client-settings.hh"
#include "lix/libstore/worker-protocol.hh"
#include "lix/libutil/pool.hh"
#include "lix/libstore/ssh.hh"
#include "lix/libutil/result.hh"
#include "lix/libutil/strings.hh"
#include "lix/libutil/json.hh"
#include <memory>

namespace nix {

struct SSHStoreConfig : virtual RemoteStoreConfig, virtual CommonSSHStoreConfig
{
    using RemoteStoreConfig::RemoteStoreConfig;
    using CommonSSHStoreConfig::CommonSSHStoreConfig;

    const Setting<Path> remoteProgram{this, "nix-daemon", "remote-program",
        "Path to the `nix-daemon` executable on the remote machine."};

    const Setting<bool> noninteractive{
        this, false, "noninteractive", "Disable interactive authentication for SSH."
    };

    const std::string name() override { return "Experimental SSH Store"; }

    std::string doc() override
    {
        return
          #include "ssh-store.md"
          ;
    }
};

class SSHStore final : public LegacyRemoteStore
{
    friend MustCallInit;

    SSHStoreConfig config_;

public:
    SSHStore(
        MustCallInit & w,
        kj::Badge<SSHStore>,
        const std::string & scheme,
        const std::string & host,
        SSHStoreConfig config,
        Activity * parent
    )
        : Store(config, parent)
        , BuildStore(config, parent)
        , RemoteStore(w, config, parent)
        , config_(std::move(config))
        , host(host)
        , ssh(host,
              config_.port,
              config_.sshKey,
              config_.sshPublicHostKey,
              config_.compress,
              config_.noninteractive)
    {
    }

    static kj::Promise<Result<std::optional<ref<Store>>>>
    open(const std::string & scheme, const Path & host, SSHStoreConfig config, Activity * parent)
    try {
        MustCallInit init;
        auto store = make_ref<SSHStore>(init, kj::Badge<SSHStore>{}, scheme, host, std::move(config), parent);
        TRY_AWAIT(init(store));
        co_return store;
    } catch (...) {
        co_return result::current_exception();
    }

    SSHStoreConfig & config() override
    {
        return config_;
    }
    const SSHStoreConfig & config() const override
    {
        return config_;
    }

    static inline const std::string scheme = "ssh-ng";

    std::string getUri() override
    {
        return scheme + "://" + host;
    }

    // FIXME extend daemon protocol, move implementation to RemoteStore
    kj::Promise<Result<std::optional<std::string>>> getBuildLogExact(const StorePath & path) override
    try {
        unsupported("getBuildLogExact");
    } catch (...) {
        return {result::current_exception()};
    }

protected:

    struct Connection : LegacyRemoteStore::Connection
    {
        // make sure this is destroyed last so the sshConn that feeds it dies first
        kj::Promise<void> logHandlerPromise{nullptr};
        std::unique_ptr<SSH::Connection> sshConn;

        ~Connection() noexcept = default;

        int getFD() const override
        {
            return sshConn->socket.get();
        }

        std::string connectErrorInfo() override
        {
            return chomp(drainFD(sshConn->stderrPipe.get(), false));
        }

        kj::Promise<void> logHandler(std::string storeUri)
        try {
            auto stderrPipe = std::move(sshConn->stderrPipe);
            auto reader = AIO().lowLevelProvider.wrapInputFd(stderrPipe.get());

            LogLineSplitter splitter;

            auto flushLine = [&](const std::string & line) { printDebug("ssh(%s): %s", storeUri, line); };

            auto buf = kj::heapArray<char>(4096);
            while (true) {
                const auto got = co_await reader->tryRead(buf.begin(), 1, buf.size());
                if (got == 0) {
                    break;
                }

                std::string_view data{buf.begin(), got};
                while (!data.empty()) {
                    if (auto line = splitter.feed(data)) {
                        flushLine(*line);
                    }
                }
            }

            if (auto line = splitter.finish(); !line.empty()) {
                flushLine(line);
            }
        } catch (std::exception & e) { // NOLINT(lix-foreign-exceptions)
            logException("remote store error", e);
        } catch (...) {
            std::terminate();
        }
    };

    kj::Promise<Result<std::shared_ptr<RemoteStore::Connection>>> reconnect() override;
    kj::Promise<Result<void>> init();

    std::string host;

    SSH ssh;

    kj::Promise<Result<void>> setOptions(RemoteStore::Connection & conn) override
    try {
        /* TODO Add a way to explicitly ask for some options to be
           forwarded. One option: A way to query the daemon for its
           settings, and then a series of params to SSHStore like
           forward-cores or forward-overridden-cores that only
           override the requested settings.
        */
        auto & legacyConn = dynamic_cast<LegacyRemoteStore::Connection &>(conn);
        if (!legacyConn.daemonNixVersion
            || !legacyConn.daemonNixVersion->contains(sshNgExtendedOptionsFeature))
        {
            co_return {result::success()};
        }

        const bool withPrefs = legacyConn.daemonNixVersion->contains(clientPreferencesFeature);

        std::map<std::string, std::string> overrides;

        auto override = [&](const auto & setting) {
            overrides.insert_or_assign(setting.name, setting.to_string());
        };

        // this protocol supports a superset of legacy ssh protocol options
        override(settings.maxSilentTime);
        override(settings.buildTimeout);
        override(settings.keepFailed);
        override(settings.keepGoing);
        if (config().hasBuilders()) {
            overrides.insert_or_assign(settings.builders.name, config().builders());
        }

        JSON blob{{"exact", overrides}};

        if (withPrefs) {
            if (auto prefs = getClientPreferences(); !prefs.empty()) {
                blob["clientPreferences"] = prefs;
            }
        }

        StringSink command;

        // set unnamed values to something safe just in case the daemon lied to us about extended options
        // clang-format off
        command << WorkerProto::Op::SetOptions
            << false // keepFailed
            << false // keepGoing
            << false // tryFallback
            << lvlError // verbosity
            << 1 // maxBuildJobs
            << settings.maxSilentTime
            << WORKER_EXTENDED_OPTIONS_KEY1
            << false // verboseBuild
            << WORKER_EXTENDED_OPTIONS_KEY2
            << WORKER_EXTENDED_OPTIONS_KEY3
            << 1 // buildCores
            << false; // useSubstitutes
        // clang-format on

        command << 1 << WORKER_EXTENDED_OPTIONS_NAME << to_string(blob);

        AsyncFdIoStream stream{AsyncFdIoStream::shared_fd{}, conn.getFD()};
        TRY_AWAIT(stream.writeFull(command.s.data(), command.s.size()));
        auto ex = TRY_AWAIT(conn.processStderr(stream, parent));
        if (ex.e) {
            std::rethrow_exception(ex.e);
        }
        co_return result::success();
    } catch (...) {
        co_return result::current_exception();
    }
};

kj::Promise<Result<std::shared_ptr<RemoteStore::Connection>>> SSHStore::reconnect()
try {
    auto conn = std::make_shared<Connection>();

    std::string command = config_.remoteProgram + " --stdio";
    if (config_.remoteStore.get() != "")
        command += " --store " + shellEscape(config_.remoteStore.get());

    conn->sshConn = ssh.startCommand(command);
    TRY_AWAIT(LegacyRemoteStore::initConnection(*conn));
    conn->logHandlerPromise = conn->logHandler(getUri());
    co_return conn;
} catch (...) {
    co_return result::current_exception();
}

kj::Promise<Result<void>> SSHStore::init()
try {
    *(co_await connection.lock()) = TRY_AWAIT(reconnect());
    co_return result::success();
} catch (...) {
    co_return result::current_exception();
}

void registerSSHStore() {
    StoreImplementations::add<SSHStore, SSHStoreConfig>({SSHStore::scheme});
}

}
