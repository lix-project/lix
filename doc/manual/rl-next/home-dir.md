---
synopsis: "use rust std::env::home_dir to find the user's home directory"
cls: [6420]
category: Breaking Changes
credits: [just1602, horrors]
---

The logic to get the user's home directory is now ported to rust and use
`std::env::home_dir()`. This function check for the value of the `HOME` env
variable, if it isn't set or it is an empty string, it looks for the value in
the `/etc/passwd` file using `getpwuid_r`. This function can return a `NULL`
value, so we check if the path returned value is empty.

Previously, the code was trying to `stat` the `HOME` env var value, and if it
was failing, then we would try to look up the value using `getpwuid`. Now, we
do not `stat` the value.
