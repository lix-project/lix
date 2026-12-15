#pragma once
///@file

#include "lix/libutil/result.hh"
#include <kj/async.h>
#include <memory>

#include <sys/types.h>
#include <vector>

namespace nix {

struct UserLock
{
    virtual ~UserLock() { }

    /**
     * Get the first and last UID.
     */
    std::pair<uid_t, uid_t> getUIDRange()
    {
        auto first = getUID();
        return {first, first + getUIDCount() - 1};
    }

    /**
     * Get the first UID.
     */
    virtual uid_t getUID() = 0;

    virtual uid_t getUIDCount() = 0;

    virtual gid_t getGID() = 0;

    virtual std::vector<gid_t> getSupplementaryGIDs() = 0;
};

/**
 * Acquire a user lock for a UID range of size `nrIds`. Note that this
 * may return nullptr if no user is available.
 */
kj::Promise<Result<std::unique_ptr<UserLock>>> acquireUserLock(uid_t nrIds, bool useUserNamespace);

bool useBuildUsers();

}
