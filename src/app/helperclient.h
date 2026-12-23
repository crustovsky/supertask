// The window's end of the root helper. Lives on the worker thread: asking
// the helper something blocks until it answers, and the worker is where
// blocking belongs.
#pragma once

#include "core/wire.h"

#include <QObject>
#include <QProcess>

class HelperClient : public QObject {
    Q_OBJECT
public:
    explicit HelperClient(QObject* parent = nullptr);
    ~HelperClient() override;

    // Returns at once. ready() or failed() follows: the password prompt
    // takes as long as the user does.
    void start();
    void stop();
    bool isReady() const { return m_ready; }

    // Nothing when the helper did not answer; it is stopped then.
    std::optional<core::Sample> sample(const core::SampleOptions& options);
    std::optional<core::SignalResult> act(core::HelperRequest::Kind kind, int pid, quint64 startTime, int value);

signals:
    void ready();
    // In words for the user; empty when they dismissed the prompt themselves.
    void failed(const QString& why);

private:
    std::optional<QByteArray> ask(const core::HelperRequest& request);
    std::optional<QByteArray> readFrame(int timeoutMs);
    void onOutput();
    void onFinished(int code, QProcess::ExitStatus status);

    QProcess m_process;
    QByteArray m_buffer;
    bool m_ready = false;
    bool m_stopping = false;
};
