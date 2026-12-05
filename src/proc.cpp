#include "proc.h"

#include <QProcess>

namespace Proc {

QString Result::lastError() const {
    const QStringList lines = QString::fromUtf8(err).trimmed().split('\n');
    return lines.last().trimmed();
}

Result run(const QStringList &args, int timeoutMs, bool keepStdout) {
    Result r;
    if (args.isEmpty())
        return r;
    QProcess p;
    if (!keepStdout)
        p.setStandardOutputFile(QProcess::nullDevice());
    p.start(args.first(), args.mid(1));
    if (!p.waitForStarted())
        return r;
    r.started = true;
    if (!p.waitForFinished(timeoutMs < 0 ? -1 : timeoutMs)) {
        r.timedOut = p.state() != QProcess::NotRunning;
        if (r.timedOut) { // a hung tool must not outlive the call
            p.kill();
            p.waitForFinished(5000);
        }
    }
    r.crashed = p.exitStatus() != QProcess::NormalExit;
    r.code = p.exitCode();
    if (keepStdout)
        r.out = p.readAllStandardOutput();
    r.err = p.readAllStandardError();
    return r;
}

} // namespace Proc
