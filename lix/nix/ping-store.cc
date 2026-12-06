#include "lix/libcmd/command.hh"
#include "lix/libmain/shared.hh"
#include "lix/libstore/store-api.hh"
#include "lix/libutil/finally.hh"
#include "lix/libutil/json.hh"
#include "ping-store.hh"

namespace nix {

struct CmdPingStore : StoreCommand, MixJSON
{
    std::string description() override
    {
        return "test whether a store can be accessed";
    }

    std::string doc() override
    {
        return
          #include "ping-store.md"
          ;
    }

    void run(ref<Store> store) override
    {
        if (!json) {
            printNotice("Store URL: %s", store->getUri());
            if (auto version = aio().blockOn(store->getVersion()))
                printNotice("Version: %s", *version);
            if (auto trusted = aio().blockOn(store->isTrustedClient()))
                printNotice("Trusted: %s", *trusted);
        } else {
            JSON res;
            Finally printRes([&]() {
                logger->cout("%s", res);
            });

            res["url"] = store->getUri();
            if (auto version = aio().blockOn(store->getVersion()))
                res["version"] = *version;
            if (auto trusted = aio().blockOn(store->isTrustedClient()))
                res["trusted"] = *trusted;
        }
    }
};

void registerNixStorePing()
{
    registerCommand2<CmdPingStore>({"store", "ping"});
}

}
