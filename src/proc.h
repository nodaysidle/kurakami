#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// External tools (ffmpeg, ffprobe, the speech-recognition python) run to the
// end, the way Python's subprocess.run(capture_output=True) does. Blocks: call
// it off the GUI thread for anything slow.
namespace Proc {

struct Result {
    bool started = false;   // false: the program is missing or not executable
    bool timedOut = false;  // killed after timeoutMs
    bool crashed = false;
    int code = -1;
    QByteArray out, err;
    bool ok() const { return started && !timedOut && !crashed && code == 0; }
    // The last non-empty line the tool wrote to stderr, or empty.
    QString lastError() const;
};

// args[0] is the program. timeoutMs < 0 waits for ever. With keepStdout false
// the output goes to /dev/null (ffmpeg writing a file says nothing useful there).
Result run(const QStringList &args, int timeoutMs = -1, bool keepStdout = true);

} // namespace Proc
