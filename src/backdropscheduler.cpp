#include "backdropscheduler.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QtGlobal>

#include "backend.h"

namespace {

constexpr int kMaxMinutes = 24 * 60;
constexpr const char *kServiceFileName = "swatch-rotate.service";
constexpr const char *kTimerFileName = "swatch-rotate.timer";
constexpr const char *kBootServiceFileName = "swatch-rotate-boot.service";

QString defaultSystemctl(const QString &overrideCmd) {
    if (!overrideCmd.isEmpty())
        return overrideCmd;
    const QString found = QStandardPaths::findExecutable("systemctl");
    return found.isEmpty() ? QStringLiteral("systemctl") : found;
}

QString defaultSystemdUserDir(const QString &overrideDir) {
    if (!overrideDir.isEmpty())
        return overrideDir;
    const QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString base = configHome.isEmpty() ? QDir::homePath() + "/.config" : configHome;
    return base + "/systemd/user";
}

QString readTrimmed(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

bool atomicWriteFile(const QString &path, const QByteArray &content, QString *errorOut) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    if (file.write(content) != content.size()) {
        file.cancelWriting();
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    if (!file.commit()) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    return true;
}

// Quote a systemd ExecStart token when it contains whitespace or quotes so a
// path with spaces never splits into bogus arguments.
QString quoteSystemdArg(const QString &arg) {
    if (!arg.contains(' ') && !arg.contains('\t') && !arg.contains('"') && !arg.contains('\\'))
        return arg;
    QString escaped = arg;
    escaped.replace('\\', "\\\\");
    escaped.replace('"', "\\\"");
    return '"' + escaped + '"';
}

bool runSync(const QString &cmd, const QStringList &args, QString *errorOut) {
    QProcess proc;
    proc.start(cmd, args);
    if (!proc.waitForStarted(5000)) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not start %1: %2").arg(cmd, proc.errorString());
        return false;
    }
    if (!proc.waitForFinished(15000)) {
        proc.kill();
        proc.waitForFinished(1000);
        if (errorOut)
            *errorOut = QStringLiteral("Timed out running %1").arg(cmd);
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (errorOut) {
            const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
            *errorOut = err.isEmpty() ? QStringLiteral("%1 exited with code %2").arg(cmd).arg(proc.exitCode()) : err;
        }
        return false;
    }
    return true;
}

void consumeOneShotBootUnit(const BackdropScheduler::RotateConfig &config) {
    const QString userDir = defaultSystemdUserDir(config.systemdUserDir);
    const QString bootUnit = userDir + "/" + QLatin1String(kBootServiceFileName);
    const QString wantsLink = userDir + "/graphical-session-pre.target.wants/" + QLatin1String(kBootServiceFileName);
    const QFileInfo linkInfo(wantsLink);
    if (!QFileInfo::exists(bootUnit) && !linkInfo.exists() && !linkInfo.isSymLink())
        return;

    // Remove the symlink and unit file directly without blocking on a
    // daemon-reload inside the graphical-session-pre.target boot transaction.
    QFile::remove(wantsLink);
    QFile::remove(bootUnit);
}

} // namespace

BackdropScheduler::RotateConfig BackdropScheduler::defaultRotateConfig() {
    RotateConfig cfg;
    cfg.currentStateDir = QDir::homePath() + "/.local/state/omarchy/current";
    cfg.userBackgroundsDir = QDir::homePath() + "/.config/omarchy/backgrounds";
    const QString found = QStandardPaths::findExecutable("omarchy-theme-bg-next");
    cfg.bgNextCmd = found.isEmpty() ? QStringLiteral("omarchy-theme-bg-next") : found;
    cfg.systemdUserDir = defaultSystemdUserDir({});
    cfg.systemctlCmd = defaultSystemctl({});
    return cfg;
}

bool BackdropScheduler::isValidIntervalMinutes(int minutes) {
    if (minutes == 0)
        return true;
    if (minutes >= 1 && minutes <= 59)
        return true;
    return minutes >= 60 && minutes <= kMaxMinutes && minutes % 60 == 0;
}

int BackdropScheduler::normalizeIntervalMinutes(int minutes) {
    if (minutes <= 0)
        return 0;
    if (minutes <= 59)
        return minutes;
    const int hours = qBound(1, (minutes + 30) / 60, 24);
    return hours * 60;
}

QString BackdropScheduler::calendarExpressionForMinutes(int minutes) {
    const int normalized = normalizeIntervalMinutes(minutes);
    if (normalized <= 0)
        return {};
    if (normalized <= 59)
        return QStringLiteral("*-*-* *:00/%1:00").arg(normalized);
    const int hours = normalized / 60;
    if (hours >= 24)
        return QStringLiteral("*-*-* 00:00:00");
    return QStringLiteral("*-*-* 00/%1:00:00").arg(hours);
}

int BackdropScheduler::parseCalendarExpression(const QString &expression) {
    const QString trimmed = expression.trimmed();
    if (trimmed.isEmpty())
        return 0;
    if (trimmed == QLatin1String("hourly") || trimmed == QLatin1String("*-*-* *:00:00"))
        return 60;
    if (trimmed == QLatin1String("daily") || trimmed == QLatin1String("*-*-* 00:00:00"))
        return 24 * 60;

    static const QRegularExpression hourStep(QStringLiteral("^\\*-\\*-\\* 00/([1-9][0-9]?):00:00$"));
    if (const QRegularExpressionMatch m = hourStep.match(trimmed); m.hasMatch()) {
        const int hours = m.captured(1).toInt();
        if (hours >= 1 && hours <= 24)
            return hours * 60;
    }

    static const QRegularExpression minuteStep(QStringLiteral("^\\*-\\*-\\* \\*:00/([1-9][0-9]?):00$"));
    if (const QRegularExpressionMatch m = minuteStep.match(trimmed); m.hasMatch()) {
        const int mins = m.captured(1).toInt();
        if (mins >= 1 && mins <= 59)
            return mins;
    }
    return 0;
}

bool BackdropScheduler::rotateCurrentThemeBackdrop(const RotateConfig &config, bool consumeBoot, QString *errorOut) {
    bool ok = true;
    const QString themeName = readTrimmed(config.currentStateDir + "/theme.name");
    if (!themeName.isEmpty()) {
        // Count distinct backdrops in the active theme only. Calling
        // omarchy-theme-bg-next with 0 backdrops shows a desktop notification,
        // and with 1 backdrop re-applies the same image, so stay quiet below 2.
        QSet<QString> distinctBackdrops;
        auto scan = [&](const QString &dirPath) {
            const QDir dir(dirPath);
            if (!dir.exists())
                return;
            const auto files = dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
            for (const QFileInfo &info : files) {
                if (info.fileName().startsWith('.') || !Backend::isMediaFile(info.fileName()))
                    continue;
                const QString canon = info.canonicalFilePath();
                distinctBackdrops.insert(canon.isEmpty() ? info.absoluteFilePath() : canon);
            }
        };
        scan(config.userBackgroundsDir + "/" + themeName);
        scan(config.currentStateDir + "/theme/backgrounds");

        if (distinctBackdrops.size() >= 2)
            ok = runSync(config.bgNextCmd, {}, errorOut);
    }

    if (consumeBoot)
        consumeOneShotBootUnit(config);

    return ok;
}

SystemdBackdropScheduler::SystemdBackdropScheduler(const QString &systemdUserDir, const QString &systemctlCmd,
                                                   const QString &rotateExecCommand, QObject *parent)
    : BackdropScheduler(parent),
      m_systemdUserDir(defaultSystemdUserDir(systemdUserDir)),
      m_systemctlCmd(defaultSystemctl(systemctlCmd)),
      m_rotateExecCommand(rotateExecCommand) {
    connect(&m_process, &QProcess::finished, this, &SystemdBackdropScheduler::handleProcessFinished);
    connect(&m_process, &QProcess::errorOccurred, this, &SystemdBackdropScheduler::handleProcessError);
}

SystemdBackdropScheduler::~SystemdBackdropScheduler() {
    m_process.disconnect();
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

QString SystemdBackdropScheduler::servicePath() const {
    return m_systemdUserDir + "/" + QLatin1String(kServiceFileName);
}

QString SystemdBackdropScheduler::timerPath() const {
    return m_systemdUserDir + "/" + QLatin1String(kTimerFileName);
}

QString SystemdBackdropScheduler::timerWantsLinkPath() const {
    return m_systemdUserDir + "/graphical-session.target.wants/" + QLatin1String(kTimerFileName);
}

QString SystemdBackdropScheduler::bootServicePath() const {
    return m_systemdUserDir + "/" + QLatin1String(kBootServiceFileName);
}

QString SystemdBackdropScheduler::bootWantsLinkPath() const {
    return m_systemdUserDir + "/graphical-session-pre.target.wants/" + QLatin1String(kBootServiceFileName);
}

QString SystemdBackdropScheduler::resolveRotateExecLine(bool consumeBoot) const {
    const QString args =
        consumeBoot ? QStringLiteral(" --rotate-backdrop --consume-boot") : QStringLiteral(" --rotate-backdrop");
    if (!m_rotateExecCommand.isEmpty())
        return quoteSystemdArg(m_rotateExecCommand) + args;
    // Prefer resolving swatch through PATH so a local ~/.local install and a
    // packaged /usr/bin install both keep working without rewriting the unit.
    if (!QStandardPaths::findExecutable("swatch").isEmpty())
        return QStringLiteral("/usr/bin/env swatch") + args;
    return quoteSystemdArg(QCoreApplication::applicationFilePath()) + args;
}

ScheduleState SystemdBackdropScheduler::readInitialState() {
    ScheduleState state;

    const QFileInfo timerLink(timerWantsLinkPath());
    if ((timerLink.exists() || timerLink.isSymLink()) && QFileInfo::exists(timerPath())) {
        QFile file(timerPath());
        if (file.open(QIODevice::ReadOnly)) {
            while (!file.atEnd()) {
                const QString line = QString::fromUtf8(file.readLine()).trimmed();
                if (line.startsWith(QLatin1String("OnCalendar="))) {
                    const int parsed = parseCalendarExpression(line.mid(QStringLiteral("OnCalendar=").size()));
                    if (parsed > 0) {
                        state.intervalMinutes = parsed;
                        break;
                    }
                }
            }
        }
    }

    const QFileInfo bootLink(bootWantsLinkPath());
    state.rotateOnNextBoot = (bootLink.exists() || bootLink.isSymLink()) && QFileInfo::exists(bootServicePath());

    m_applied = state;
    return state;
}

void SystemdBackdropScheduler::apply(const ScheduleState &state, bool keepAliveOnExit) {
    ScheduleState normalized = state;
    normalized.intervalMinutes = normalizeIntervalMinutes(state.intervalMinutes);
    const Request req{normalized, keepAliveOnExit};

    // Keep the event loop alive while a final keep or revert finishes so
    // closing the window never abandons systemctl halfway through.
    if (req.keepAliveOnExit && !m_locker)
        m_locker = std::make_unique<QEventLoopLocker>();

    if (m_running) {
        m_pending = req;
        return;
    }

    startRequest(req);
}

bool SystemdBackdropScheduler::writeTimerUnits(int intervalMinutes, QString *errorOut) const {
    const QString calendar = calendarExpressionForMinutes(intervalMinutes);
    if (calendar.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid schedule interval");
        return false;
    }

    const QString service = QStringLiteral(
                                "[Unit]\n"
                                "Description=Rotate the current Omarchy theme backdrop on schedule\n"
                                "ConditionEnvironment=OMARCHY_PATH\n"
                                "ConditionEnvironment=WAYLAND_DISPLAY\n"
                                "\n"
                                "[Service]\n"
                                "Type=oneshot\n"
                                "Environment=PATH=%h/.local/bin:/usr/share/omarchy/bin:/usr/local/bin:/usr/bin\n"
                                "ExecStart=%1\n")
                                .arg(resolveRotateExecLine(false));

    const QString timer = QStringLiteral(
                              "[Unit]\n"
                              "Description=Rotate the current Omarchy theme backdrop by the clock\n"
                              "PartOf=graphical-session.target\n"
                              "\n"
                              "[Timer]\n"
                              "OnCalendar=%1\n"
                              "AccuracySec=1min\n"
                              "\n"
                              "[Install]\n"
                              "WantedBy=graphical-session.target\n")
                              .arg(calendar);

    return atomicWriteFile(servicePath(), service.toUtf8(), errorOut)
           && atomicWriteFile(timerPath(), timer.toUtf8(), errorOut);
}

bool SystemdBackdropScheduler::writeBootUnit(QString *errorOut) const {
    // Run before graphical-session-pre.target (matching Omarchy's own early
    // session units) so the background symlink updates before Hyprland,
    // omarchy-shell, and owed.service start and pick up the backdrop/intro.
    const QString service = QStringLiteral(
                                "[Unit]\n"
                                "Description=Rotate to the next Omarchy theme backdrop on next boot\n"
                                "Before=graphical-session-pre.target\n"
                                "\n"
                                "[Service]\n"
                                "Type=oneshot\n"
                                "Environment=PATH=%h/.local/bin:/usr/share/omarchy/bin:/usr/local/bin:/usr/bin\n"
                                "ExecStart=%1\n"
                                "\n"
                                "[Install]\n"
                                "WantedBy=graphical-session-pre.target\n")
                                .arg(resolveRotateExecLine(true));

    return atomicWriteFile(bootServicePath(), service.toUtf8(), errorOut);
}

bool SystemdBackdropScheduler::removeTimerUnits(QString *errorOut) const {
    for (const QString &path : {timerPath(), servicePath()}) {
        if (QFileInfo::exists(path) && !QFile::remove(path)) {
            if (errorOut)
                *errorOut = QStringLiteral("Could not remove %1").arg(path);
            return false;
        }
    }
    return true;
}

bool SystemdBackdropScheduler::removeBootUnit(QString *errorOut) const {
    if (QFileInfo::exists(bootServicePath()) && !QFile::remove(bootServicePath())) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not remove %1").arg(bootServicePath());
        return false;
    }
    return true;
}

void SystemdBackdropScheduler::startRequest(const Request &request) {
    m_active = request;
    const bool timerChanged = request.state.intervalMinutes != m_applied.intervalMinutes;
    const bool bootChanged = request.state.rotateOnNextBoot != m_applied.rotateOnNextBoot;

    if (!timerChanged && !bootChanged) {
        emit applied(m_applied);
        if (!m_pending.has_value())
            m_locker.reset();
        return;
    }

    if (!m_running) {
        m_running = true;
        emit busyChanged(true);
    }

    m_steps.clear();
    QString writeError;
    bool needsReload = false;

    if (timerChanged) {
        if (request.state.intervalMinutes > 0) {
            if (!writeTimerUnits(request.state.intervalMinutes, &writeError)) {
                emit failed(QStringLiteral("schedule"), writeError);
                finishCurrent(false);
                return;
            }
            needsReload = true;
        } else {
            const QFileInfo link(timerWantsLinkPath());
            if (QFileInfo::exists(timerPath()) || QFileInfo::exists(servicePath()) || link.exists() || link.isSymLink()) {
                m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("disable"),
                                             QStringLiteral("--now"), QLatin1String(kTimerFileName)},
                                            true,
                                            false});
                needsReload = true;
            }
        }
    }

    if (bootChanged) {
        if (request.state.rotateOnNextBoot) {
            if (!writeBootUnit(&writeError)) {
                emit failed(QStringLiteral("schedule"), writeError);
                finishCurrent(false);
                return;
            }
            needsReload = true;
        } else {
            const QFileInfo link(bootWantsLinkPath());
            if (QFileInfo::exists(bootServicePath()) || link.exists() || link.isSymLink()) {
                m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("disable"),
                                             QLatin1String(kBootServiceFileName)},
                                            false,
                                            true});
                needsReload = true;
            }
        }
    }

    if (needsReload)
        m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("daemon-reload")}, false, false});

    if (timerChanged && request.state.intervalMinutes > 0) {
        m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("enable"), QStringLiteral("--now"),
                                     QLatin1String(kTimerFileName)},
                                    false,
                                    false});
        // Restarting the timer re-arms the updated OnCalendar expression when
        // switching between two active intervals without firing the service.
        m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("restart"), QLatin1String(kTimerFileName)},
                                    false,
                                    false});
    }

    if (bootChanged && request.state.rotateOnNextBoot) {
        // Enable without --now so rotation waits for the next graphical session.
        m_steps.enqueue(CommandStep{{QStringLiteral("--user"), QStringLiteral("enable"),
                                     QLatin1String(kBootServiceFileName)},
                                    false,
                                    false});
    }

    if (m_steps.isEmpty()) {
        m_applied = request.state;
        finishCurrent(true);
        return;
    }

    startNextCommand();
}

void SystemdBackdropScheduler::startNextCommand() {
    if (m_steps.isEmpty()) {
        m_applied = m_active.state;
        finishCurrent(true);
        return;
    }
    m_activeStep = m_steps.dequeue();
    m_process.start(m_systemctlCmd, m_activeStep.args);
}

void SystemdBackdropScheduler::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    const QString stderrText = QString::fromUtf8(m_process.readAllStandardError()).trimmed();
    const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0;

    if (!ok) {
        const QString detail = stderrText.isEmpty() ? QString::number(exitCode) : stderrText;
        emit failed(QStringLiteral("schedule"), detail);
        finishCurrent(false);
        return;
    }

    QString removeError;
    if (m_activeStep.removeTimerUnitsAfter && !removeTimerUnits(&removeError)) {
        emit failed(QStringLiteral("schedule"), removeError);
        finishCurrent(false);
        return;
    }
    if (m_activeStep.removeBootUnitAfter && !removeBootUnit(&removeError)) {
        emit failed(QStringLiteral("schedule"), removeError);
        finishCurrent(false);
        return;
    }

    startNextCommand();
}

void SystemdBackdropScheduler::handleProcessError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart)
        return;
    emit failed(QStringLiteral("schedule"), m_systemctlCmd);
    finishCurrent(false);
}

void SystemdBackdropScheduler::finishCurrent(bool succeeded) {
    m_steps.clear();
    if (succeeded)
        emit applied(m_applied);

    if (m_pending.has_value()) {
        const Request next = *m_pending;
        m_pending.reset();
        startRequest(next);
        return;
    }

    m_running = false;
    m_locker.reset();
    emit busyChanged(false);
}
