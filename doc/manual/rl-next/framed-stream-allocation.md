---
synopsis: "Framed streams no longer allocate the size a peer declares"
cls: [7008]
category: Fixes
credits: [raito]
---

In the Nix daemon protocol (legacy one), there's a concept of framed streams
where you can send data with fixed-size header that tells you about the size of
what follows.

An unprivileged client can speak it to transfer large amounts of data. The size
is client controlled and we were allocating client-passed sizes.

In practice, this means that if a client demands 4GiB, we would allocate an
array of 4GiB which turns this protocol into an easy denial of service vector
of the daemon or remote stores.

We have now turned that part of the code robust by buffering frames through
a fixed-size window and draining abandoned streams in fixed-size steps, so the
declared size never controls our memory usage.
