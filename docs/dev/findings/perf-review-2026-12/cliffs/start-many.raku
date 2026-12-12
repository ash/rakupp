# F9: 4,000 small start blocks.
say (await (^4_000).map: { start { $_ + 1 } }).sum;
