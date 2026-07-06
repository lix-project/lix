#include "lix/libutil/url.hh"
#include "lix/libutil/url-parts.hh"
#include "lix/libutil/split.hh"
#include "lix/libutil/strings.hh"
#include "regex.hh"
#include "lix/lix-rs/utils.hh"
#include "lix/lix-rs/main.gen.hh"

namespace nix {

std::regex refRegex = regex::parse(refRegexS, std::regex::ECMAScript);
std::regex badGitRefRegex = regex::parse(badGitRefRegexS, std::regex::ECMAScript);
std::regex revRegex = regex::parse(revRegexS, std::regex::ECMAScript);
std::regex flakeIdRegex = regex::parse(flakeIdRegexS, std::regex::ECMAScript);
std::regex flakeShorthandRegex = regex::parse(flakeShorthandRegexS, std::regex::ECMAScript);

static std::map<std::string, std::string> to_query_map(
    rust::std::collections::hash_map::
        HashMap<rust::std::ffi::OsString, rust::std::option::Option<rust::std::ffi::OsString>> && map
)
{
    std::map<std::string, std::string> ret;
    for (auto & pair : map.iter()) {
        ret.emplace(
            to_std_string(pair.f0),
            to_std_string(
                rust::Ref<rust::Option<rust::std::ffi::OsString>>(pair.f1).clone().unwrap_or_default()
            )
        );
    }
    return ret;
}

ParsedURL parseURL(const std::string & url)
{
    return match_result(
        rust::lix::url::parse_url(rust::to_string(url)),
        [&](auto rs_url) {
            std::map<std::string, std::string> query = match_result(
                rs_url.query_map(), to_query_map, [&](auto err) -> std::map<std::string, std::string> {
                    throw BadURL(to_std_string(err.to_string()));
                }
            );
            auto p_url = ParsedURL{
                .url = url,
                .base = to_std_string(rs_url.base_str()),
                .scheme = to_std_string(rs_url.scheme()),
                .authority = to_std_string(rs_url.authority()),
                .path = rust::to_std_string(rs_url.path_decoded()),
                .query = query,
                .fragment = to_std_string(rs_url.fragment_decoded().unwrap_or_default()),
            };
            auto & auth = p_url.authority;
            if (auth && auth != "" && parseUrlScheme(p_url.scheme).transport == "file") {
                throw BadURL("file:// URL '%s' has unexpected authority '%s'", url, *auth);
            }
            return p_url;
        },
        [&](auto err) -> ParsedURL { throw BadURL(to_std_string(err.to_string())); }
    );
}

std::string percentDecode(std::string_view in)
{
    return rust::to_std_string(rust::lix::url::percent_decode(rust::to_string(in)));
}

std::map<std::string, std::string> decodeQuery(const std::string & query)
{
    return match_result(
        rust::lix::url::decode_query(rust::to_string(query)),
        to_query_map,
        [&](auto err) -> std::map<std::string, std::string> {
            throw BadURL("invalid query: %s", to_std_string(err.to_string()));
        }
    );
}

const static std::string allowedInQuery = ":@/?";
const static std::string allowedInPath = ":@/";

std::string percentEncode(std::string_view s, std::string_view keep)
{
    std::string res;
    for (auto & c : s)
        // unreserved + keep
        if ((c >= 'a' && c <= 'z')
            || (c >= 'A' && c <= 'Z')
            || (c >= '0' && c <= '9')
            || strchr("-._~", c)
            || keep.find(c) != std::string::npos)
            res += c;
        else
            res += fmt("%%%02X", 0xff & (unsigned int) c);
    return res;
}

std::string encodeQuery(const std::map<std::string, std::string> & ss)
{
    std::string res;
    bool first = true;
    for (auto & [name, value] : ss) {
        if (!first) res += '&';
        first = false;
        res += percentEncode(name, allowedInQuery);
        res += '=';
        res += percentEncode(value, allowedInQuery);
    }
    return res;
}

std::string ParsedURL::to_string() const
{
    return
        scheme
        + ":"
        + (authority ? "//" + *authority : "")
        + percentEncode(path, allowedInPath)
        + (query.empty() ? "" : "?" + encodeQuery(query))
        + (fragment.empty() ? "" : "#" + percentEncode(fragment));
}

bool ParsedURL::operator ==(const ParsedURL & other) const
{
    return
        scheme == other.scheme
        && authority == other.authority
        && path == other.path
        && query == other.query
        && fragment == other.fragment;
}

/**
 * Parse a URL scheme of the form '(applicationScheme\+)?transportScheme'
 * into a tuple '(applicationScheme, transportScheme)'
 *
 * > parseUrlScheme("http") == ParsedUrlScheme{ {}, "http"}
 * > parseUrlScheme("tarball+http") == ParsedUrlScheme{ {"tarball"}, "http"}
 */
ParsedUrlScheme parseUrlScheme(std::string_view scheme)
{
    auto application = splitPrefixTo(scheme, '+');
    auto transport = scheme;
    return ParsedUrlScheme {
        .application = application,
        .transport = transport,
    };
}

}
