// What the window and the root helper say to each other over the helper's
// stdin and stdout: frames of a 4-byte length and a payload. The helper
// takes exactly the requests below, checks every field and refuses the
// rest. Nothing in a request is a path or a command.
#pragma once

#include "sampler.h"
#include "signal.h"

#include <optional>

namespace core {

struct HelperRequest {
    enum Kind : quint8 { Sample = 1, Signal = 2, Nice = 3 };
    Kind kind = Sample;
    SampleOptions options; // Sample
    int pid = 0;           // Signal, Nice
    quint64 startTime = 0; // Signal, Nice
    int value = 0;         // the signal, or the nice value
};

constexpr quint32 MaxRequest = 64;
constexpr quint32 MaxReply = 16 * 1024 * 1024;
inline const char* const HelperHello = "supertask-helper 1";

QByteArray encode(const HelperRequest& request);
// Nothing unless the payload is exactly one well-formed request: a known
// kind, a PID above 0, one of the four signals the window sends, a nice
// value a process can have, and no byte left over.
std::optional<HelperRequest> decodeRequest(const QByteArray& payload);

QByteArray encode(const Sample& sample);
std::optional<Sample> decodeSample(const QByteArray& payload);

QByteArray encode(SignalResult result);
std::optional<SignalResult> decodeResult(const QByteArray& payload);

QByteArray frame(const QByteArray& payload);
enum class Frame { Incomplete, Ready, TooLarge };
// Moves the first whole frame of buffer into payload.
Frame takeFrame(QByteArray& buffer, QByteArray& payload, quint32 maxSize);

} // namespace core
