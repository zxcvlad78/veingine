#include "veingine/net/socket.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace n = veingine::net;
namespace {
int failing_command = -1;
int failed_fd = -1;
unsigned failure_count{};
void require(bool condition, const char *description) {
    if (!condition) {
        fprintf(stderr, "POSIX fallback: %s\n", description);
        abort();
    }
}
}
extern "C" int __real_fcntl(int, int, ...);
extern "C" int __wrap_fcntl(int fd, int command, ...) {
    if (command == failing_command) {
        failed_fd = fd;
        ++failure_count;
        errno = EIO;
        return -1;
    }
    if (command == F_GETFD || command == F_GETFL)
        return __real_fcntl(fd, command);
    require(command == F_SETFD || command == F_SETFL, "unexpected native flag operation");
    va_list arguments;
    va_start(arguments, command);
    const int value = va_arg(arguments, int);
    va_end(arguments);
    return __real_fcntl(fd, command, value);
}

namespace {
void arm(int command) {
    failing_command = command;
    failed_fd = -1;
    failure_count = 0;
}
void rejected(n::NetResult status, n::NetSocket out) {
    failing_command = -1;
    require(status.status == n::net_system_error && status.error == EIO, "native error propagated");
    require(!n::net_socket_assigned(out) && failure_count == 1 && failed_fd >= 0, "no owner published");
    errno = 0;
    require(__real_fcntl(failed_fd, F_GETFD) < 0 && errno == EBADF, "failed descriptor consumed");
}
void readiness(n::NetSocket socket, unsigned interest) {
    unsigned events{};
    require(n::net_poll(socket, interest, 1000, &events).status == n::net_ok &&
            (events & interest), "actual loopback readiness");
}
void client_connect(n::NetSocket *socket, const n::NetAddress *address) {
    auto r = n::net_tcp_connect(socket, address);
    if (r.status == n::net_would_block) {
        readiness(*socket, n::net_writable);
        r = n::net_tcp_finish_connect(*socket);
    }
    require(r.status == n::net_ok, "actual client connected");
}
void run(int command) {
    n::NetAddress address{};
    require(n::net_address(&address, n::loopback_ipv4, 0).status == n::net_ok, "endpoint");
    n::NetSocket out{};
    arm(command);{const auto status = n::net_udp_open(&out, &address);rejected(status, out);}
    arm(command);{const auto status = n::net_tcp_listen(&out, &address, 2);rejected(status, out);}

    n::NetSocket listener{}, client{};
    require(n::net_tcp_listen(&listener, &address, 2).status == n::net_ok &&
            n::net_local_address(listener, &address).status == n::net_ok, "listener");
    arm(command);{const auto status = n::net_tcp_connect(&out, &address);rejected(status, out);}
    client_connect(&client, &address);
    readiness(listener, n::net_readable);
    n::NetAddress remote = address;
    uint8_t before[sizeof(remote)];memcpy(before, &remote, sizeof(remote));
    arm(command);{const auto status = n::net_tcp_accept(listener, &out, &remote);rejected(status, out);}
    require(!memcmp(&remote, before, sizeof(remote)), "remote output unchanged");
    n::net_close(&client);
    client_connect(&client, &address);
    readiness(listener, n::net_readable);
    require(n::net_tcp_accept(listener, &out, &remote).status == n::net_ok, "listener usable after failure");
    const int fd_flags = __real_fcntl(out.fd, F_GETFD), flags = __real_fcntl(out.fd, F_GETFL);
    require(fd_flags >= 0 && (fd_flags & FD_CLOEXEC) && flags >= 0 && (flags & O_NONBLOCK), "owner flags");
    n::net_close(&out);
    n::net_close(&client);
    n::net_close(&listener);
}
}
int main() {
    const int operations[]{F_GETFD, F_SETFD, F_GETFL, F_SETFL};
    for (int command : operations)
        run(command);
    puts("POSIX fallback: 16 actual socket/fcntl failure cases; descriptor and publication rollback PASS");
}
