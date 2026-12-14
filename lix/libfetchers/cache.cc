#include "lix/libfetchers/cache.hh"
#include "libstore/pathlocks.hh"
#include "libutil/hash.hh"
#include "libutil/result.hh"
#include "lix/libstore/sqlite.hh"
#include "lix/libutil/async.hh"
#include "lix/libutil/sync.hh"
#include "lix/libstore/store-api.hh"
#include "lix/libutil/json.hh"
#include "lix/libutil/types.hh"
#include "lix/libutil/users.hh"

#include <optional>

namespace nix::fetchers {

static const char * schema = R"sql(

create table if not exists Cache (
    input     text not null,
    info      text not null,
    path      text not null,
    immutable integer not null,
    timestamp integer not null,
    primary key (input)
);
)sql";

struct CacheImpl : Cache
{
    struct State
    {
        SQLite db;
        SQLiteStmt add, lookup;
    };

    Sync<State, AsyncMutex> _state;

    CacheImpl()
    {
        auto state(_state.lockSync(always_progresses));

        auto dbPath = getCacheDir() + "/nix/fetcher-cache-v1.sqlite";
        // It would be silly to fail fetcher operations if e.g. the user has no
        // XDG_CACHE_HOME and their HOME directory doesn't exist.
        // We'll warn the user if that happens, but fallback to an in-memory
        // backend for the SQLite database.
        try {
            createDirs(dirOf(dbPath));
        } catch (SysError const & ex) {
            printTaggedWarning("ignoring error initializing Lix fetcher cache: %s", ex.what());
            dbPath = ":memory:";
        }

        state->db = SQLite(dbPath);
        state->db.isCache();
        state->db.exec(schema, always_progresses);

        state->add = state->db.create(
            "insert or replace into Cache(input, info, path, immutable, timestamp) values (?, ?, ?, ?, ?)");

        state->lookup = state->db.create(
            "select info, path, immutable, timestamp from Cache where input = ?");
    }

    kj::Promise<Result<void>>
    add(ref<Store> store,
        const Attrs & inAttrs,
        const Attrs & infoAttrs,
        const StorePath & storePath,
        bool locked) override
    try {
        // NOLINTNEXTLINE(cppcoreguidelines-avoid-capturing-lambda-coroutines)
        TRY_AWAIT(retrySQLite([&]() -> kj::Promise<Result<void>> {
            try {
                // clang-format off
                (co_await _state.lock())->add.use()
                    (attrsToJSON(inAttrs).dump())
                    (attrsToJSON(infoAttrs).dump())
                    (store->printStorePath(storePath))
                    (locked)
                    (time(0)).exec();
                // clang-format on
                co_return result::success();
            } catch (...) {
                co_return result::current_exception();
            }
        }));
        co_return result::success();
    } catch (...) {
        co_return result::current_exception();
    }

    kj::Promise<Result<std::optional<std::pair<Attrs, StorePath>>>> lookup(
        ref<Store> store,
        const Attrs & inAttrs) override
    try {
        if (auto res = TRY_AWAIT(lookupExpired(store, inAttrs))) {
            if (!res->expired)
                co_return std::make_pair(std::move(res->infoAttrs), std::move(res->storePath));
            printDebug("ignoring expired cache entry '%s'", attrsToJSON(inAttrs).dump());
        }
        co_return std::nullopt;
    } catch (...) {
        co_return result::current_exception();
    }

    kj::Promise<Result<std::variant<std::pair<Attrs, StorePath>, Lock>>>
    lookupOrLock(ref<Store> store, const Attrs & inAttrs) override
    try {
        // In order to avoid fetching the same input multiple times
        // concurrently, we first acquire a lock based on the input attributes.
        auto hashResult = hashString(HashType::SHA256, attrsToJSON(inAttrs).dump());
        auto lockPath = getCacheDir() + "/nix/fetcher-lock-" + base32Encode(hashResult);
        auto pathLock = TRY_AWAIT(lockPathAsync(lockPath));
        // Once this lock is acquired, we check if the input is already present
        // in the cache (which requires locking the cache db)
        auto lookedUp = TRY_AWAIT(lookup(store, inAttrs));
        // We return either the cache hit or the lock; this allows fetchers to
        // keep a lock on fetching the input in question if it's not already in
        // the cache, and otherwise frees the cache db up again.
        std::variant<std::pair<Attrs, StorePath>, Lock> result(
            Lock(badge(), std::make_shared<PathLock>(std::move(pathLock)))
        );
        if (lookedUp) {
            // Reassigning the variant frees the lock
            result = *lookedUp;
        }
        co_return result;
    } catch (...) {
        co_return result::current_exception();
    }

    kj::Promise<Result<std::optional<LookupResult>>> lookupExpired(
        ref<Store> store,
        const Attrs & inAttrs) override
    try {
        std::optional<LookupResult> cached;
        std::string infoJSON;
        auto inAttrsJSON = attrsToJSON(inAttrs).dump();

        {
            auto state(co_await _state.lock());
            auto stmt(state->lookup.use()(inAttrsJSON));
            if (!stmt.next()) {
                printDebug("did not find cache entry for '%s'", inAttrsJSON);
                co_return std::nullopt;
            }

            infoJSON = stmt.getStr(0);
            auto storePath = store->parseStorePath(stmt.getStr(1));
            auto locked = stmt.getInt(2) != 0;
            auto timestamp = stmt.getInt(3);

            cached = LookupResult{
                .expired =
                    !locked && (settings.tarballTtl.get() == 0 || timestamp + settings.tarballTtl < time(0)),
                .infoAttrs = jsonToAttrs(json::parse(infoJSON, "a fetcher cache entry")),
                .storePath = std::move(storePath)
            };
        }

        if (!TRY_AWAIT(store->useValidPath(cached->storePath))) {
            // FIXME: we could try to substitute 'storePath'.
            printDebug("ignoring disappeared cache entry '%s'", inAttrsJSON);
            co_return std::nullopt;
        }

        printDebug(
            "using cache entry '%s' -> '%s', '%s'",
            inAttrsJSON,
            infoJSON,
            store->printStorePath(cached->storePath)
        );

        co_return cached;
    } catch (...) {
        co_return result::current_exception();
    }
};

kj::Promise<Result<ref<Cache>>> getCache()
try {
    static auto cache = make_ref<CacheImpl>();
    co_return cache;
} catch (...) {
    co_return result::current_exception();
}
}
