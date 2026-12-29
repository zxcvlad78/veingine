# Veingine V408 — native module CI fixture

An independent, code-only fixture of the seven existing modules used by the
Veingine native module CI workflows. No renderer, game, editor, game assets,
binaries, credentials or runtime logs are included. The fixture is for
testing the existing scoped standalone profiles, not a full engine release.
The three existing workflows configure native modules on Linux, Windows and
macOS; the latter two require actual hosted runners. The Net/Session tests
are local loopback with TLS and ECS projection disabled in this profile.
The positioned AssetServer profile uses native regular-file handles without
full chosen-path filesystem functionality. The standalone tests do not
establish full engine portability.
