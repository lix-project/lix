---
synopsis: "Improve tarball fetcher error when tarball doesn't contain one root file"
cls: [7012]
category: Features
credits: [ma27]
---

The error when trying to fetch a tarball with less or more than one root file in it was improved
to be explicit that only one file is allowed and shows up to the first 10 files, e.g.

```
$ nix eval --expr 'builtins.fetchTarball "file:///home/ma27/Projects/lix/foo2.tar.xz"' --impure
error:
       … while calling the 'fetchTarball' builtin
         at «string»:1:1:
            1| builtins.fetchTarball "file:///home/ma27/Projects/lix/foo2.tar.xz"
             | ^

       error: tarball 'file:///home/ma27/Projects/lix/foo2.tar.xz' contains an unexpected number of top-level files (expected 1, got 3).

       Showing first 3 entries:
       * regular COPYING
       * directory misc
       * regular CONTRIBUTING.md
```
