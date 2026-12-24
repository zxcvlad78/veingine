#pragma once
#include "veingine/net/tls.hpp"
namespace veingine::examples::veinbash::server {
// Cold operator-selected files only, not assets, not match/checkpoint state.
// The resolved inode is pinned and checked before provider file loading.
// Private keys must be owned by this process user and inaccessible to group/other.
// Owned fd, close by caller. Private files are owner-only.
int local_security_file_open(const char *path,bool private_file);
net::NetTlsContext *local_tls_server_context(const char *chain,const char *private_key);
net::NetTlsContext *local_tls_client_context(const char *trust,const char *expected_name);
}
