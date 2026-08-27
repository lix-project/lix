#include "lix/lix-rs/utils.hh"
#include "lix/libutil/types.hh"
#include "lix/lix-rs/main.gen.hh"

#include <optional>
#include <pwd.h>
#include <sys/types.h>
#include <unistd.h>

namespace nix {

std::optional<Path> tryGetHome()
{
    return match_result(
        rust::lix::users::get_home(),
        [&](auto home_rs) { return rust::to_std_string(home_rs.into_os_string()); },
        [&](auto err) -> std::optional<Path> { return std::nullopt; }
    );
}

Path getHome()
{
    return rust::to_std_string(unwrap(rust::lix::users::get_home()).into_os_string());
}

Path getCacheDir()
{
    return rust::to_std_string(unwrap(rust::lix::users::get_cache_dir()).into_os_string());
}


Path getConfigDir()
{
    return rust::to_std_string(unwrap(rust::lix::users::get_config_dir()).into_os_string());
}

std::vector<Path> getConfigDirs()
{
    auto paths_rs =  unwrap(rust::lix::users::get_config_dirs());

    std::vector<Path> paths;
    for (auto path : paths_rs.iter()) {
        paths.push_back(rust::to_std_string(path.as_ref().as_os_str()));
    }

    return paths;
}

Path getDataDir()
{
    return rust::to_std_string(unwrap(rust::lix::users::get_data_dir()).into_os_string());
}

Path getStateDir()
{
    return rust::to_std_string(unwrap(rust::lix::users::get_state_dir()).into_os_string());
}

Path createNixStateDir()
{
    return rust::to_std_string(unwrap(rust::lix::users::create_nix_state_dir()).into_os_string());
}

}
