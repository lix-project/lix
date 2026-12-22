#pragma once
///@file

#include "lix/libstore/store-api.hh"

namespace nix {

kj::Promise<Result<std::string>> formatGraphML(Store & store, StorePathSet && roots);
}
