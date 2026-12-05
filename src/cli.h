#pragma once

#include <QStringList>
#include <optional>

// The command line: kurakami --doctor, --logs, --scan, --setup-whisper,
// import, fetch-lrc, --help, --version. Each runs without a window (and with
// the app open or closed). nullopt means: no command, start the app.
namespace Cli {
// Whether args (without the program name) are a command, decided before any
// QCoreApplication exists: then main makes one without a window.
bool handles(const QStringList &args);
std::optional<int> run(const QStringList &args);
} // namespace Cli
