#include "lix/libexpr/eval.hh"
#include "lix/libexpr/eval-settings.hh"
#include "lix/libexpr/extra-primops.hh"
#include "lix/libstore/store-api.hh"
#include "lix/libfetchers/fetchers.hh"
#include "lix/libstore/filetransfer.hh"
#include "lix/libfetchers/registry.hh"
#include "lix/libutil/regex.hh"
#include "lix/libutil/url.hh"

#include <ctime>
#include <iomanip>
#include <regex>

namespace nix {

Value emitTreeAttrs(
    Evaluator & state,
    const fetchers::Tree & tree,
    const fetchers::Input & input,
    bool emptyRevFallback,
    bool forceDirty
)
{
    assert(input.isLocked());

    auto attrs = state.buildBindings(10);

    attrs.insert(state.symbols.sym_outPath, state.paths.mkStorePathString(tree.storePath));

    // FIXME: support arbitrary input attributes.

    auto narHash = input.getNarHash();
    assert(narHash);
    attrs.insert("narHash", {NewValueAs::string, narHash->to_sri()});

    if (input.getType() == "git")
        attrs.insert(
            "submodules",
            {NewValueAs::boolean, fetchers::maybeGetBoolAttr(input.attrs, "submodules").value_or(false)}
        );

    if (!forceDirty) {
        // NOTE shortrevs have inherent ambiguity problems and should never have been used here at all.
        auto shortRev = [&](const Hash & hash) { return base16Encode(hash).substr(0, 7); };

        if (auto rev = input.getRev()) {
            attrs.insert("rev", {NewValueAs::string, base16Encode(*rev)});
            attrs.insert("shortRev", {NewValueAs::string, shortRev(*rev)});
        } else if (emptyRevFallback) {
            // Backwards compat for `builtins.fetchGit`: dirty repos return an empty sha1 as rev
            auto emptyHash = Hash(HashType::SHA1);
            attrs.insert("rev", {NewValueAs::string, base16Encode(emptyHash)});
            attrs.insert("shortRev", {NewValueAs::string, shortRev(emptyHash)});
        }

        if (auto revCount = input.getRevCount())
            attrs.insert("revCount", {NewValueAs::integer, NixInt::Inner(*revCount)});
        else if (emptyRevFallback)
            attrs.insert("revCount", {NewValueAs::integer, 0});
    }

    if (auto dirtyRev = fetchers::maybeGetStrAttr(input.attrs, "dirtyRev")) {
        attrs.insert("dirtyRev", {NewValueAs::string, *dirtyRev});
        attrs.insert(
            "dirtyShortRev", {NewValueAs::string, *fetchers::maybeGetStrAttr(input.attrs, "dirtyShortRev")}
        );
    }

    if (auto lastModified = input.getLastModified()) {
        attrs.insert("lastModified", {NewValueAs::integer, *lastModified});
        attrs.insert(
            "lastModifiedDate",
            {NewValueAs::string, fmt("%s", std::put_time(std::gmtime(&*lastModified), "%Y%m%d%H%M%S"))}
        );
    }

    return {NewValueAs::attrs, attrs};
}

std::string fixURI(std::string uri, EvalState & state, const std::string & defaultScheme = "file")
{
    state.ctx.paths.checkURI(uri);
    if (uri.find("://") == std::string::npos) {
        const auto p = ParsedURL {
            .scheme = defaultScheme,
            .authority = "",
            .path = uri
        };
        return p.to_string();
    } else {
        return uri;
    }
}

std::string fixURIForGit(std::string uri, EvalState & state)
{
    /* Detects scp-style uris (e.g. git@github.com:NixOS/nix) and fixes
     * them by removing the `:` and assuming a scheme of `ssh://`
     * */
    static std::regex scp_uri = regex::parse("([^/]*)@(.*):(.*)");
    if (uri[0] != '/' && std::regex_match(uri, scp_uri))
        return fixURI(std::regex_replace(uri, scp_uri, "$1@$2/$3"), state, "ssh");
    else
        return fixURI(uri, state);
}

struct FetchTreeParams {
    bool emptyRevFallback = false;
    bool allowNameArgument = false;
};

static Value fetchTree(
    EvalState & state,
    const PosIdx pos,
    Value ** args,
    std::optional<std::string> type,
    const FetchTreeParams & params = FetchTreeParams{}
)
{
    fetchers::Input input;
    NixStringContext context;

    state.forceValue(*args[0], pos);

    if (args[0]->type() == nAttrs) {
        state.forceAttrs(*args[0], pos, "while evaluating the argument passed to builtins.fetchTree");

        fetchers::Attrs attrs;

        if (auto aType = args[0]->attrs()->get(state.ctx.symbols.sym_type)) {
            if (type)
                state.ctx.errors.make<EvalError>(
                    "unexpected attribute 'type'"
                ).atPos(pos).debugThrow();
            type = state.forceStringNoCtx(
                aType->value,
                aType->pos,
                "while evaluating the `type` attribute passed to builtins.fetchTree"
            );
        } else if (!type) {
            state.ctx.errors.make<EvalError>("attribute 'type' is missing in call to 'fetchTree'")
                .atPos(pos)
                .debugThrow();
        }

        attrs.emplace("type", type.value());

        for (auto & attr : *args[0]->attrs()) {
            if (attr.name == state.ctx.symbols.sym_type) {
                continue;
            }
            state.forceValue(attr.value, attr.pos);
            if (attr.value.type() == nPath || attr.value.type() == nString) {
                auto s =
                    state
                        .coerceToString(
                            attr.pos, attr.value, context, "", StringCoercionMode::Strict, false
                        )
                        .toOwned();
                attrs.emplace(state.ctx.symbols[attr.name],
                    state.ctx.symbols[attr.name] == "url"
                    ? type == "git"
                      ? fixURIForGit(s, state)
                      : fixURI(s, state)
                    : s);
            } else if (attr.value.type() == nBool) {
                attrs.emplace(state.ctx.symbols[attr.name], Explicit<bool>{attr.value.boolean()});
            } else if (attr.value.type() == nInt) {
                auto intValue = attr.value.integer().value;

                if (intValue < 0) {
                    state.ctx.errors.make<EvalError>("negative value given for fetchTree attr %1%: %2%", state.ctx.symbols[attr.name], intValue).atPos(pos).debugThrow();
                }
                unsigned long asUnsigned = intValue;

                attrs.emplace(state.ctx.symbols[attr.name], asUnsigned);
            } else {
                state.ctx.errors
                    .make<TypeError>(
                        "fetchTree argument '%s' is %s while a string, Boolean or integer is "
                        "expected",
                        state.ctx.symbols[attr.name],
                        showType(attr.value)
                    )
                    .debugThrow();
            }
        }

        if (!params.allowNameArgument)
            if (auto nameIter = attrs.find("name"); nameIter != attrs.end())
                state.ctx.errors.make<EvalError>(
                    "attribute 'name' isn’t supported in call to 'fetchTree'"
                ).atPos(pos).debugThrow();

        // HACK: When using `fetchGit`, locking with only the hash should happen
        //       as we don't care about flake shenanigans about `lastModified`
        if (type == "git" && attrs.contains("narHash")) {
            using namespace std::literals::string_literals;
            attrs["type"] = "\0git-locked"s;
        }

        input = fetchers::Input::fromAttrs(std::move(attrs));
    } else {
        auto url = state.coerceToString(pos, *args[0], context,
                "while evaluating the first argument passed to the fetcher",
                StringCoercionMode::Strict, false).toOwned();

        if (type == "git") {
            fetchers::Attrs attrs;
            attrs.emplace("type", "git");
            attrs.emplace("url", fixURIForGit(url, state));
            input = fetchers::Input::fromAttrs(std::move(attrs));
        } else {
            input = fetchers::Input::fromURL(fixURI(url, state));
        }
    }

    if (!evalSettings.pureEval && !input.isDirect())
        input = state.aio.blockOn(lookupInRegistries(state.ctx.store, input)).first;

    if (evalSettings.pureEval && !input.isLocked()) {
        state.ctx.errors.make<EvalError>("in pure evaluation mode, 'fetchTree' requires a locked input").atPos(pos).debugThrow();
    }

    auto [tree, input2] = state.aio.blockOn(input.fetch(state.ctx.store));

    state.ctx.paths.allowPath(tree.storePath);

    return emitTreeAttrs(state.ctx, tree, input2, params.emptyRevFallback, false);
}

Value prim_fetchTree(EvalState & state, Value ** args)
{
    return fetchTree(state, noPos, args, std::nullopt, FetchTreeParams{.allowNameArgument = false});
}

static Value fetch(
    EvalState & state, const PosIdx pos, Value ** args, const std::string & who, bool unpack, std::string name
)
{
    std::vector<std::string> urls;
    std::optional<Hash> expectedHash;

    state.forceValue(*args[0], pos);

    if (args[0]->type() == nAttrs) {

        for (auto & attr : *args[0]->attrs()) {
            std::string_view n(state.ctx.symbols[attr.name]);
            if (n == "url")
                urls.push_back(
                    std::string(state.forceStringNoCtx(
                        attr.value, attr.pos, "while evaluating the url we should fetch"
                    ))
                );
            else if (n == "sha256") {
                expectedHash = newHashAllowEmpty(
                    state.forceStringNoCtx(
                        attr.value,
                        attr.pos,
                        "while evaluating the sha256 of the content we should fetch"
                    ),
                    HashType::SHA256
                );
            } else if (n == "name")
                name = state.forceStringNoCtx(
                    attr.value,
                    attr.pos,
                    "while evaluating the name of the content we should fetch"
                );
            else {
                state.ctx.errors.make<EvalError>("unsupported argument '%s' to '%s'", n, who)
                    .atPos(pos)
                    .debugThrow();
            }
        }

        if (urls.empty()) {
            state.ctx.errors.make<EvalError>("'url' argument required").atPos(pos).debugThrow();
        }
    } else
        urls.push_back(
            std::string(state.forceStringNoCtx(*args[0], pos, "while evaluating the url we should fetch"))
        );

    if (who == "fetchTarball") {
        assert(urls.size() == 1);
        urls = evalSettings.resolvePseudoUrl(urls[0]);
    }

    for (const auto & url : urls) {
        state.ctx.paths.checkURI(url);
    }

    if (evalSettings.pureEval && !expectedHash)
        state.ctx.errors.make<EvalError>("in pure evaluation mode, '%s' requires a 'sha256' argument", who).atPos(pos).debugThrow();

    // early exit if pinned and already in the store
    if (expectedHash && expectedHash->type == HashType::SHA256) {
        for (const auto & url : urls) {
            auto nameForThisUrl = name == "" ? baseNameOf(url) : name;
            auto expectedPath = state.ctx.store->makeFixedOutputPath(
                nameForThisUrl,
                FixedOutputInfo{
                    .method = unpack ? FileIngestionMethod::Recursive : FileIngestionMethod::Flat,
                    .hash = *expectedHash,
                    .references = {}
                }
            );

            if (state.aio.blockOn(state.ctx.store->isValidPath(expectedPath))) {
                return state.ctx.paths.allowAndSetStorePathString(expectedPath);
            }
        }
    }

    std::string selectedUrl;
    std::optional<StorePath> obtainedStorePath = std::nullopt;
    std::list<std::string> downloadErrors;

    // TODO: fetching may fail, yet the path may be substitutable.
    //       https://github.com/NixOS/nix/issues/4313
    for (const auto & url : urls) {
        try {
            auto nameForThisUrl = std::string(name == "" ? baseNameOf(url) : name);
            auto storePath = unpack
                ? state.aio
                      .blockOn(
                          fetchers::downloadTarball(
                              state.ctx.store, url, nameForThisUrl, expectedHash != Hash(HashType::SHA256)
                          )
                      )
                      .tree.storePath
                : state.aio
                      .blockOn(
                          fetchers::downloadFile(
                              state.ctx.store, url, nameForThisUrl, expectedHash != Hash(HashType::SHA256)
                          )
                      )
                      .storePath;

            selectedUrl = url;
            obtainedStorePath = storePath;
        } catch (FileTransferError & e) {
            downloadErrors.push_back(e.what());
            printDebug("fetching '%s' has failed, continuing onto the next url: %s", url, e.msg());
        }
    }

    if (!obtainedStorePath) {
        throw Error("%s", Uncolored(formatExceptions("fetching any of the URLs has failed", downloadErrors)));
    }

    if (expectedHash) {
        auto hash = unpack ? state.aio.blockOn(state.ctx.store->queryPathInfo(*obtainedStorePath))->narHash
                           : hashFile(HashType::SHA256, state.ctx.store->toRealPath(*obtainedStorePath));
        if (hash != *expectedHash) {
            state.ctx.errors
                .make<EvalError>(
                    "hash mismatch in file downloaded from '%s':\n  specified: %s\n  got:       %s",
                    selectedUrl,
                    expectedHash->to_sri(),
                    hash.to_sri()
                )
                .withExitStatus(102)
                .debugThrow();
        }
    }

    return state.ctx.paths.allowAndSetStorePathString(*obtainedStorePath);
}

Value prim_fetchurl(EvalState & state, Value ** args)
{
    return fetch(state, noPos, args, "fetchurl", false, "");
}

Value prim_fetchTarball(EvalState & state, Value ** args)
{
    return fetch(state, noPos, args, "fetchTarball", true, "source");
}

Value prim_fetchGit(EvalState & state, Value ** args)
{
    return fetchTree(
        state, noPos, args, "git", FetchTreeParams{.emptyRevFallback = true, .allowNameArgument = true}
    );
}

}
