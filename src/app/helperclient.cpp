#include "helperclient.h"

#include <QElapsedTimer>

namespace {

const char installed[] = "/usr/lib/supertask/supertask-helper";

} // namespace

HelperClient::HelperClient(QObject* parent)
    : QObject(parent)
    , m_process(this) // a child, so it changes thread together with this
{
    m_process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &HelperClient::onOutput);
    connect(&m_process, &QProcess::finished, this, &HelperClient::onFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            emit failed(QStringLiteral("Admin mode needs pkexec (the polkit package), and it could not be started."));
    });
}

HelperClient::~HelperClient()
{
    stop();
}

void HelperClient::start()
{
    if (m_process.state() != QProcess::NotRunning)
        return;
    m_buffer.clear();
    m_ready = false;
    m_stopping = false;
    // SUPERTASK_HELPER runs a helper from the build tree as the user, with
    // no pkexec: for the tests. It gains nothing a user does not have.
    const QString own = qEnvironmentVariable("SUPERTASK_HELPER");
    if (own.isEmpty())
        m_process.start(QStringLiteral("pkexec"), {QString::fromLatin1(installed)});
    else
        m_process.start(own, QStringList());
}

void HelperClient::stop()
{
    m_ready = false;
    m_stopping = true;
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_process.closeWriteChannel(); // the helper exits when its stdin closes
    if (!m_process.waitForFinished(1000)) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

// Before the hello, output arrives through the event loop. After it, the
// helper speaks only when asked, and ask() reads the answer itself.
void HelperClient::onOutput()
{
    if (m_ready)
        return;
    m_buffer += m_process.readAllStandardOutput();
    QByteArray hello;
    const core::Frame state = core::takeFrame(m_buffer, hello, 64);
    if (state == core::Frame::Incomplete)
        return;
    if (state == core::Frame::Ready && hello == core::HelperHello) {
        m_ready = true;
        emit ready();
        return;
    }
    stop();
    emit failed(QStringLiteral("The helper at %1 is not the one this supertask was built with.").arg(QLatin1String(installed)));
}

void HelperClient::onFinished(int code, QProcess::ExitStatus)
{
    const bool was = m_ready;
    m_ready = false;
    if (m_stopping)
        return;
    // pkexec: 126 when the user dismissed the prompt, 127 when nobody
    // could be asked or the answer was no.
    if (was)
        emit failed(QStringLiteral("The admin helper stopped. Admin mode is off."));
    else if (code == 126)
        emit failed(QString());
    else if (code == 127)
        emit failed(QStringLiteral("Admin mode was not granted. If no password prompt appeared, no polkit agent is "
                                   "running: start hyprpolkitagent. If the helper is missing, install supertask "
                                   "from its package."));
    else
        emit failed(QStringLiteral("The admin helper could not start (exit code %1).").arg(code));
}

std::optional<QByteArray> HelperClient::readFrame(int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        m_buffer += m_process.readAllStandardOutput();
        QByteArray payload;
        const core::Frame state = core::takeFrame(m_buffer, payload, core::MaxReply);
        if (state == core::Frame::Ready)
            return payload;
        const int left = timeoutMs - int(timer.elapsed());
        if (state == core::Frame::TooLarge || left <= 0 || !m_process.waitForReadyRead(left))
            return std::nullopt;
    }
}

std::optional<QByteArray> HelperClient::ask(const core::HelperRequest& request)
{
    if (!m_ready)
        return std::nullopt;
    m_process.write(core::frame(core::encode(request)));
    std::optional<QByteArray> reply = readFrame(3000);
    if (!reply) {
        stop();
        emit failed(QStringLiteral("The admin helper stopped answering. Admin mode is off."));
    }
    return reply;
}

std::optional<core::Sample> HelperClient::sample(const core::SampleOptions& options)
{
    core::HelperRequest request;
    request.options = options;
    const auto reply = ask(request);
    return reply ? core::decodeSample(*reply) : std::nullopt;
}

std::optional<core::SignalResult> HelperClient::act(core::HelperRequest::Kind kind, int pid, quint64 startTime, int value)
{
    core::HelperRequest request;
    request.kind = kind;
    request.pid = pid;
    request.startTime = startTime;
    request.value = value;
    const auto reply = ask(request);
    return reply ? core::decodeResult(*reply) : std::nullopt;
}
