---
args: ['--repl-overlays', '{PWD}/repl-overlay-fail.nix']
should_fail: True
files: ['repl-overlay-fail.nix']
---

`repl-overlays` that fail to evaluate should error.

```output
Lix VERSION
Type :? for help.
Loading 'repl-overlays'...
error:
       … while calling anonymous lambda
         at «string»:1:16:
            1| info: initial: functions:
             |                ^
            2| let

       … while evaluating overlaysOutput
         at «string»:8:1:
            7| in
            8| overlaysOutput
             | ^
            9|

       … while calling the 'foldl'' builtin
         at «string»:4:20:
            3|   final = initial // overlaysOutput;
            4|   overlaysOutput = builtins.foldl' (
             |                    ^
            5|     prev: function: prev // (function info final (initial // prev))

       … while calling anonymous lambda
         at «string»:5:11:
            4|   overlaysOutput = builtins.foldl' (
            5|     prev: function: prev // (function info final (initial // prev))
             |           ^
            6|   ) { } functions;

       … from call site
         at «string»:5:30:
            4|   overlaysOutput = builtins.foldl' (
            5|     prev: function: prev // (function info final (initial // prev))
             |                              ^
            6|   ) { } functions;

       … while calling anonymous lambda
         at /pwd/repl-overlay-fail.nix:1:14:
            1| info: final: prev: builtins.abort "uh oh!"
             |              ^
            2|

       … while calling the 'abort' builtin
         at /pwd/repl-overlay-fail.nix:1:20:
            1| info: final: prev: builtins.abort "uh oh!"
             |                    ^
            2|

       error: evaluation aborted with the following error message: 'uh oh!'
```
