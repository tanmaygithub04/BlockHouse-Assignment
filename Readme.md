Orderbook Reconstruction from MBO to MBP-10
==========================================

## Usage
```bash
make
./reconstruction_blockhouse data/mbo.csv
```

## My Approach & Thought Process

This was an interesting problem - converting raw order events into 10-level orderbook snapshots. I focused on getting correctness first, then optimizing for speed.

### Core Design Decisions

**Data Structures**: I went with `std::map` for price levels because they auto-sort (bids descending, asks ascending). Yeah, it's O(log n) per operation, but for 10 levels it's fast enough and keeps the code simple. Used `std::unordered_map` for order lookups since I need O(1) access by order ID.

**Memory Strategy**: Pre-allocated the order map to 100k entries. This helped avoid a ton of rehashing as orders came in. I also cache the top 10 levels on each side to avoid repeatedly iterating through the full map.

**T-F-C Handling**: This was tricky. The assignment says to treat Trade-Fill-Cancel as a single trade affecting the opposite side. I track pending trades by timestamp+price, then when Cancel comes in, I apply it to the opposite side of the original Trade. Took me a few iterations to get this right.

### Performance Optimizations

**Fixed-point arithmetic**: Converting prices to integers (multiply by 1e9) was a big win. Integer comparisons are much faster than floating point, and I avoid precision issues.

**CSV parsing**: Wrote a custom parser using `string_view` to avoid string copies. The built-in `atoi` was too slow, so I rolled my own that's about 3x faster for this use case.

**Output buffering**: Initially I was writing each line directly to the file - terrible for performance. Added a 1MB buffer that gets flushed at the end. Reduced I/O calls dramatically.

**Compiler flags**: Used `-O3 -march=native -flto -ffast-math`. The link-time optimization actually helped quite a bit for this codebase.

## What Worked Well

**Processing speed**: Getting around 125k events/second on my machine, which feels pretty good for a single-threaded implementation. The fixed-point math and cached top levels definitely helped here.

**Memory usage**: Stays under 50MB even for large datasets. The pre-allocation strategy worked out well.

**Code organization**: Split everything into logical classes (MarketSideManager, MarketReconstructionEngine, CSVDataProcessor) which made debugging much easier.

## What I'd Do Differently

**Timestamp parsing**: I hardcoded the year as 2025 and did some quick math for the date parsing. Works fine for this dataset but obviously not production-ready. A proper datetime library would be better.

**Price formatting**: Spent way too much time getting the trailing zero behavior right (5.9 vs 5.90). Should have looked at the expected output format more carefully from the start.

**Error handling**: Pretty minimal right now. In a real system you'd want much more robust error checking and recovery.

**Testing**: I validated against the provided output but didn't write proper unit tests. The T-F-C logic especially could use more comprehensive testing.

## Limiting Factors

**Single-threaded**: Didn't parallelize anything. For this dataset size it's not necessary, but for real-time feeds you'd probably want multiple threads - one for parsing, one for orderbook updates, etc.

**Memory allocation**: Still doing some dynamic allocation in the price level maps. Could probably squeeze out more performance with a custom allocator or object pools.

**I/O bound**: For large files, you're probably I/O bound anyway, so CPU optimizations hit diminishing returns pretty quickly.

## Performance Notes

Current performance on the test dataset:
- ~125k events/second processing rate  
- 7-8 microseconds average latency per event
- Processes 5,886 events in about 47ms
- Memory usage stays around 50MB

The bottlenecks are probably the map operations for price level management and the CSV parsing. The T-F-C sequence tracking adds some overhead but it's necessary for correctness.

## Dependencies & Build

Just standard C++17 - no external libs. The Makefile has the usual targets:
- `make` - optimized build
- `make test` - build and run 
- `make clean` - cleanup

Pretty straightforward stuff.