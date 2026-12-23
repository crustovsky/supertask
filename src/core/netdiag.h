// TCP bytes per socket, from the kernel's socket diagnostics (INET_DIAG,
// the source of "ss -i"). Any user may ask for every socket's counters;
// which process owns a socket is a separate question, answered from the
// socket inodes in /proc/<pid>/fd, and only for processes one may read.
//
// UDP is not here, so QUIC and HTTP/3 traffic is not counted, and a
// connection that opens and closes between two samples is never seen.
#pragma once

#include <QByteArrayView>

#include <optional>
#include <vector>

namespace core {

struct SocketBytes {
    quint32 inode = 0;
    quint64 bytes = 0; // acknowledged by the peer plus received, since the socket opened
};

// A buffer of netlink messages as recv() returned it. Messages that are
// cut short or carry no tcp_info are skipped. done is set when the dump's
// end marker is in the buffer, and failed when the kernel reported an error.
std::vector<SocketBytes> parseInetDiag(QByteArrayView buffer, bool* done = nullptr, bool* failed = nullptr);

// Every TCP socket of this network namespace, IPv4 and IPv6. Nothing when
// the kernel cannot be asked.
std::optional<std::vector<SocketBytes>> querySockets();

// The inode in a /proc/<pid>/fd link target "socket:[12345]", else 0.
quint32 socketInode(QByteArrayView linkTarget);

} // namespace core
