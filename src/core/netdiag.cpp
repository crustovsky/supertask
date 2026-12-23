#include "netdiag.h"

#include "fields.h"

#include <QByteArray>

#include <cstddef>
#include <cstring>

#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace core {

std::vector<SocketBytes> parseInetDiag(QByteArrayView buffer, bool* done, bool* failed)
{
    std::vector<SocketBytes> sockets;
    // Copied out field by field: nothing says the buffer is aligned.
    qsizetype at = 0;
    while (buffer.size() - at >= qsizetype(sizeof(nlmsghdr))) {
        nlmsghdr header;
        std::memcpy(&header, buffer.data() + at, sizeof header);
        if (header.nlmsg_len < sizeof header || qsizetype(header.nlmsg_len) > buffer.size() - at)
            break; // cut short
        const QByteArrayView message = buffer.sliced(at, header.nlmsg_len);
        at += NLMSG_ALIGN(header.nlmsg_len);
        if (header.nlmsg_type == NLMSG_DONE) {
            if (done)
                *done = true;
            break;
        }
        if (header.nlmsg_type == NLMSG_ERROR) {
            if (failed)
                *failed = true;
            break;
        }
        const qsizetype attributes = NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(inet_diag_msg));
        if (header.nlmsg_type != SOCK_DIAG_BY_FAMILY || message.size() < attributes)
            continue;
        inet_diag_msg diag;
        std::memcpy(&diag, message.data() + NLMSG_HDRLEN, sizeof diag);

        qsizetype offset = attributes;
        while (message.size() - offset >= qsizetype(sizeof(rtattr))) {
            rtattr attribute;
            std::memcpy(&attribute, message.data() + offset, sizeof attribute);
            if (attribute.rta_len < sizeof attribute || qsizetype(attribute.rta_len) > message.size() - offset)
                break;
            const QByteArrayView payload = message.sliced(offset + qsizetype(RTA_LENGTH(0)), attribute.rta_len - RTA_LENGTH(0));
            offset += RTA_ALIGN(attribute.rta_len);
            // An older kernel sends a shorter tcp_info; it must reach past
            // the two counters to be of use.
            const size_t needed = offsetof(tcp_info, tcpi_bytes_received) + sizeof(__u64);
            if (attribute.rta_type != INET_DIAG_INFO || size_t(payload.size()) < needed)
                continue;
            __u64 acked = 0, received = 0;
            std::memcpy(&acked, payload.data() + offsetof(tcp_info, tcpi_bytes_acked), sizeof acked);
            std::memcpy(&received, payload.data() + offsetof(tcp_info, tcpi_bytes_received), sizeof received);
            if (diag.idiag_inode)
                sockets.push_back({diag.idiag_inode, quint64(acked) + quint64(received)});
        }
    }
    return sockets;
}

std::optional<std::vector<SocketBytes>> querySockets()
{
    const int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (fd < 0)
        return std::nullopt;
    const timeval timeout{0, 300000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);

    std::vector<SocketBytes> all;
    bool ok = true;
    QByteArray buffer(32768, Qt::Uninitialized);
    for (const int family : {AF_INET, AF_INET6}) {
        struct {
            nlmsghdr header;
            inet_diag_req_v2 request;
        } message{};
        message.header.nlmsg_len = sizeof message;
        message.header.nlmsg_type = SOCK_DIAG_BY_FAMILY;
        message.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
        message.request.sdiag_family = __u8(family);
        message.request.sdiag_protocol = IPPROTO_TCP;
        message.request.idiag_states = ~0u; // connected or not: a closing socket still counts
        message.request.idiag_ext = 1 << (INET_DIAG_INFO - 1);
        if (send(fd, &message, sizeof message, 0) != ssize_t(sizeof message)) {
            ok = false;
            break;
        }
        bool done = false, failed = false;
        while (!done && !failed) {
            const ssize_t n = recv(fd, buffer.data(), size_t(buffer.size()), 0);
            if (n <= 0) {
                failed = true;
                break;
            }
            const std::vector<SocketBytes> part = parseInetDiag(QByteArrayView(buffer.constData(), n), &done, &failed);
            all.insert(all.end(), part.begin(), part.end());
        }
        if (failed) {
            ok = false;
            break;
        }
    }
    close(fd);
    if (!ok)
        return std::nullopt;
    return all;
}

quint32 socketInode(QByteArrayView linkTarget)
{
    if (!linkTarget.startsWith("socket:[") || !linkTarget.endsWith(']'))
        return 0;
    quint32 inode = 0;
    return fields::number(linkTarget.sliced(8, linkTarget.size() - 9), inode) ? inode : 0;
}

} // namespace core
