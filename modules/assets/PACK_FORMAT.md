# VNGPCK version 1

An immutable, little-endian byte container. The archive is deliberately unaware of
resource decoders: asset_server_create_packed mounts a single source and ordinary
typed AssetServer requests still invoke their registered loaders. There are no
extraction, decompression, overlay, or hot-reload-by-replacing-package operations
in this version. Applications can use the TOC to enumerate and inspect assets.

## Layout

Header (40 bytes):
- byte 0: eight bytes VNGPCK, NUL, 0x01 (format version 1).
- byte 8: u32 flags (must be zero).
- byte 12: u32 entry count.
- byte 16: u64 absolute TOC offset.
- byte 24: u64 TOC size.
- byte 32: u32 CRC32C of the complete TOC.
- byte 36: u32 reserved (must be zero).

Payloads start at byte 40 in strict ascending bytewise key order. All extents must
be contiguous and end exactly at the TOC offset (zero-length assets are allowed).
The TOC is last, with no trailing bytes. Each entry consists of u32 key length
(not including terminator), u32 payload CRC32C, u64 absolute payload offset, u64
payload size, and the UTF-8 key followed by a NUL. The canonical key is relative
to the asset root, without redundant slash, dot, dot-dot, or backslash
components and without ASCII control characters. Duplicate keys are invalid.
Header extents, arithmetic, counts and caller budget checks precede TOC
allocation. Every entry is validated before its publication.

The writer accepts an explicit manifest of keys, sorts it deterministically and
uses confined regular-file descriptors for inputs. The shared atomic file writer
publishes a new archive without replacing an existing target. The input file
snapshot is checked before and after each read. There is no global filesystem
snapshot guarantee across different input files or directory power-loss durability.

The reader pins a regular-file descriptor and validates the whole TOC at mount.
Payloads are checked lazily on access (CRC32C + pinned inode size/timestamp snapshot).
CRC32C detects accidental corruption, not authenticity or adversarial tampering.
Application/network identity or trusted mod signatures require a stronger
independent policy; no encryption, compression, or type-specific metadata are
included in this byte-container version. Resource type is supplied by the
AssetServer request's registered loader, not untrusted archive metadata.
