#pragma once

#include <QEventLoopLocker>
#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

struct ScheduleState {
    int intervalMinutes = 0;
    bool rotateOnNextBoot = false;

    bool operator==(const ScheduleState &other) const {
        return intervalMinutes == other.intervalMinutes && rotateOnNextBoot == other.rotateOnNextBoot;
    }
    bool operator!=(const ScheduleState &other) const { return !(*this == other); }
};

// Schedules sequential backdrop rotation within the active Omarchy theme using
// wall-clock OnCalendar timers and a one-shot next-boot user service. Abstract
// so tests and offscreen screenshot runs can inject a fake without touching the
// user's real systemd units.
class BackdropScheduler : public QObject {
    Q_OBJECT

public:
    struct RotateConfig {
        QString currentStateDir;
        QString userBackgroundsDir;
        QString bgNextCmd;
        QString systemdUserDir;
        QString systemctlCmd;
    };

    static RotateConfig defaultRotateConfig();
    static bool isValidIntervalMinutes(int minutes);
    static int normalizeIntervalMinutes(int minutes);
    static QString calendarExpressionForMinutes(int minutes);
    static int parseCalendarExpression(const QString &expression);

    // Headless entry point for `swatch --rotate-backdrop [--consume-boot]`.
    // Advances sequentially to the next backdrop in the current theme when it
    // has at least two backdrops; never changes the theme and exits silently on
    // single- or zero-backdrop themes. When consumeBoot is true, disables and
    // removes the one-shot next-boot unit afterwards.
    static bool rotateCurrentThemeBackdrop(const RotateConfig &config, bool consumeBoot = false,
                                           QString *errorOut = nullptr);

    explicit BackdropScheduler(QObject *parent = nullptr) : QObject(parent) {}
    ~BackdropScheduler() override = default;

    virtual ScheduleState readInitialState() = 0;
    virtual void apply(const ScheduleState &state, bool keepAliveOnExit) = 0;
    virtual bool isBusy() const = 0;
    virtual ScheduleState appliedState() const = 0;

signals:
    void busyChanged(bool busy);
    void applied(const ScheduleState &state);
    void failed(const QString &kind, const QString &detail);
};

// Writes ~/.config/systemd/user/swatch-rotate.{service,timer} and
// swatch-rotate-boot.service atomically, and enables or disables them
// asynchronously via systemctl --user.
class SystemdBackdropScheduler : public BackdropScheduler {
    Q_OBJECT

public:
    explicit SystemdBackdropScheduler(const QString &systemdUserDir = {}, const QString &systemctlCmd = {},
                                      const QString &rotateExecCommand = {}, QObject *parent = nullptr);
    ~SystemdBackdropScheduler() override;

    ScheduleState readInitialState() override;
    void apply(const ScheduleState &state, bool keepAliveOnExit) override;
    bool isBusy() const override { return m_running; }
    ScheduleState appliedState() const override { return m_applied; }

private:
    struct Request {
        ScheduleState state;
        bool keepAliveOnExit = false;
    };

    struct CommandStep {
        QStringList args;
        bool removeTimerUnitsAfter = false;
        bool removeBootUnitAfter = false;
    };

    QString servicePath() const;
    QString timerPath() const;
    QString timerWantsLinkPath() const;
    QString bootServicePath() const;
    QString bootWantsLinkPath() const;
    QString resolveRotateExecLine(bool consumeBoot) const;
    bool writeTimerUnits(int intervalMinutes, QString *errorOut) const;
    bool writeBootUnit(QString *errorOut) const;
    bool removeTimerUnits(QString *errorOut) const;
    bool removeBootUnit(QString *errorOut) const;

    void startRequest(const Request &request);
    void startNextCommand();
    void finishCurrent(bool succeeded);
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleProcessError(QProcess::ProcessError error);

    QString m_systemdUserDir;
    QString m_systemctlCmd;
    QString m_rotateExecCommand;

    QProcess m_process;
    QQueue<CommandStep> m_steps;
    CommandStep m_activeStep;
    bool m_running = false;
    Request m_active;
    std::optional<Request> m_pending;
    std::unique_ptr<QEventLoopLocker> m_locker;
    ScheduleState m_applied;
};

// Stores the scheduled state in memory only; used by offscreen screenshots and
// tests that do not exercise systemd.
class NoopBackdropScheduler : public BackdropScheduler {
    Q_OBJECT

public:
    explicit NoopBackdropScheduler(ScheduleState initialState = {}, QObject *parent = nullptr)
        : BackdropScheduler(parent), m_applied(initialState) {
        m_applied.intervalMinutes = normalizeIntervalMinutes(m_applied.intervalMinutes);
    }

    ScheduleState readInitialState() override { return m_applied; }

    void apply(const ScheduleState &state, bool) override {
        m_applied = state;
        m_applied.intervalMinutes = normalizeIntervalMinutes(m_applied.intervalMinutes);
        emit applied(m_applied);
    }

    bool isBusy() const override { return false; }
    ScheduleState appliedState() const override { return m_applied; }

private:
    ScheduleState m_applied;
};
