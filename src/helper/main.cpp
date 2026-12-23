// supertask-helper: started by the window through pkexec, it runs the same
// collector as root and acts on processes the user may not touch. It talks
// over stdin and stdout only, takes the fixed requests of core/wire.h, and
// exits when the window closes its end or sends anything else.
#include "core/sampler.h"
#include "core/signal.h"
#include "core/wire.h"

#include <cerrno>
#include <ctime>

#include <unistd.h>

namespace {

bool send(const QByteArray& payload)
{
    const QByteArray framed = core::frame(payload);
    qsizetype done = 0;
    while (done < framed.size()) {
        const ssize_t n = write(STDOUT_FILENO, framed.constData() + done, size_t(framed.size() - done));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        done += n;
    }
    return true;
}

qint64 now()
{
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return time.tv_sec * 1000000000LL + time.tv_nsec;
}

} // namespace

int main()
{
    core::Sampler sampler("/proc");
    if (!send(core::HelperHello))
        return 1;

    QByteArray buffer;
    char chunk[256];
    for (;;) {
        QByteArray payload;
        const core::Frame state = core::takeFrame(buffer, payload, core::MaxRequest);
        if (state == core::Frame::TooLarge)
            return 2;
        if (state == core::Frame::Incomplete) {
            const ssize_t n = read(STDIN_FILENO, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return 0; // the window is gone
            buffer.append(chunk, n);
            continue;
        }
        const auto request = core::decodeRequest(payload);
        if (!request)
            return 2; // not something the window sends: stop, do not guess

        QByteArray reply;
        switch (request->kind) {
        case core::HelperRequest::Sample:
            reply = core::encode(sampler.sample(now(), request->options));
            break;
        case core::HelperRequest::Signal:
            reply = core::encode(core::sendSignal("/proc", request->pid, request->startTime, request->value));
            break;
        case core::HelperRequest::Nice:
            reply = core::encode(core::setNice("/proc", request->pid, request->startTime, request->value));
            break;
        }
        if (!send(reply))
            return 1;
    }
}
