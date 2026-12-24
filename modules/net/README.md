# Optional secure stream

Plain TCP/UDP and existing framed sessions remain the default. Build with
`-DVEINGINE_NET_TLS=ON` to enable the OpenSSL 3 provider for **TLS 1.3 over
TCP**. The build requires OpenSSL's SSL and Crypto libraries; it fails at
configuration if they are missing. OFF builds do not link those libraries.

For a secure server, create a `net_tls_server_context(chain_pem,key_pem)`
from operator-provided certificate chain and unencrypted PEM key. For a
client, create `net_tls_client_context(trust_pem,expected_peer_name)` with
an explicit trusted CA file and expected DNS name (ASCII/IDNA A-label) or
numeric IP. DNS/IP SAN verification is required; legacy CN fallback,
insecure verification, implicit system trust and plaintext downgrade are
not supported. File loading is explicit cold setup, not part of a tick.

Pass `{NetSecurityMode::tls,context}` as `NetSessionConfig::security`
(or the optional argument of `net_peer_attach` for direct use). Context
creation failure must be handled; explicit TLS with null context, wrong
role or plaintext with a context is invalid. The listener and attached
peers retain the immutable context, so callers may release their own
reference after successfully opening them. Peer and session teardown
release retained references. Do not copy owning socket/peer/session
structures.

No new application protocol: the existing frame ring, size/channel/type
bounds, session version handshake, peer generation, RPC schemas and
deadlines are reused. The TLS handshake precedes version negotiation.
Direct secure peers use `net_peer_handshake` before frames. Bounded
provider BIO pairs hold at most two maximum TLS ciphertext records per
direction; raw TCP pump reuses the nonblocking send/receive primitives
(with per-send SIGPIPE suppression). Application write retry retains
the original ring pointer and length. A new record is not initiated
under cipher-output pressure, so both sides may still read. Session close
drains preceding data and requires authenticated TLS close_notify; raw
TCP EOF without the alert is a fault.

This authenticates the **server certificate**, not a player. It is not
player admission, account authentication, a WAN server deployment, or
an authorization change. Veinbash's existing loopback development
transport stays plaintext until a separate deliberate integration.

Tests create ephemeral ECDSA test keys and a test CA in a private temporary
directory using the installed OpenSSL CLI, then remove them. They never
modify system trust or ship keys/assets. Provider semantics:
[SSL_get_error](https://docs.openssl.org/3.5/man3/SSL_get_error/),
[SSL_write](https://docs.openssl.org/3.5/man3/SSL_write/),
[SSL_shutdown](https://docs.openssl.org/3.5/man3/SSL_shutdown/).
