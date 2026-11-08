info: initial: functions:
let
  final = initial // overlaysOutput;
  overlaysOutput = builtins.foldl' (
    prev: function: prev // (function info final (initial // prev))
  ) { } functions;
in
overlaysOutput
