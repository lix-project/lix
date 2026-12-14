---
synopsis: "URL Parsing has moved to rust"
cls: [5836]
category: "Breaking Changes"
credits: [rootile]
---

URL Parsing is now done using the rust url crate. This results in the following (breaking) changes:
- non-UTF8 encoded URLs are no longer valid (common result of `file://$some_dir` with non-UTF8 paths) and must be percent encoded. While this should not have a big impact, it is still breaking.
- Scoped IPv6 URLs (RFC4007) are no longer supported and will result in failures. Using scoped IPv6 addresses via SSH configuration is still possible, e.g. by using custom ssh configuration files
  or with environment overrides such as `NIX_SSHOPTS=-oHostname=scoped-ipv6`.
- IPv6 addresses must be enclosed in square brackets when used in a URL: `ssh-ng://2001:db8::f00` will no longer work, `ssh-ng://[2001:db8::f00]` must be used instead.
- URLs without a path (and missing a trailing slash) will now always have a trailing slash once parsed. This *should not* break anything, but might on weird setup.
- URLs with invalid Percent encoding (fewer than 2 hex chars) no longer throw an error, but are passed as-is into the resulting URL
- URLs with empty query keys are no longer valid. This is done to be more complient with the URL specification and should have no real impact.
