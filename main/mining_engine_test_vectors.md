# Mining engine verification vectors

The engine hashes an 80-byte Bitcoin header as SHA256(SHA256(header)).
Before deployment, verify the implementation against the Bitcoin genesis
header and its known double-SHA256 digest using a host-side test or a device
test. The nonce is stored little-endian in bytes 76..79. The target comparison
uses Bitcoin's little-endian uint256 byte order.

The engine is intentionally an isolated primitive at this stage: it accepts a
fully assembled header and share/block targets. The Stratum parser/job builder
must construct those values and call `mining_engine_start()`; it is not yet
wired to a live pool session.
