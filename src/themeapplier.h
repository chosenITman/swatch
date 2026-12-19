#pragma once

#include <QEventLoopLocker>
#include <QObject>
#include <QProcess>
#include <QString>
#include <memory>
#include <optional>

struct ApplyRequest {
    QString themeSlug;
    QString backgroundPath;
    bool backgroundFromUserDir = false;
    bool keepAliveOnExit = false;
};

// Applies a theme and/or backdrop to the desktop asynchronously. Abstract so
// tests and offscreen screenshot runs can inject a fake without touching the
// user's real theme.
class ThemeApplier : public QObject {
    Q_OBJECT

public:
    explicit ThemeApplier(QObject *parent = nullptr) : QObject(parent) {}
    ~ThemeApplier() override = default;

    virtual void setInitialState(const QString &themeSlug, const QString &backgroundPath) = 0;
    virtual void apply(const ApplyRequest &request) = 0;
    virtual bool isBusy() const = 0;
    virtual QString appliedThemeSlug() const = 0;
    virtual QString appliedBackgroundPath() const = 0;

signals:
    void busyChanged(bool busy);
    void applied(const QString &themeSlug, const QString &backgroundPath);
    void failed(const QString &kind, const QString &detail);
};

// Runs omarchy-theme-set and omarchy-theme-bg-set off the GUI thread,
// serializing requests so rapid scrolling skips stale intermediates.
class OmarchyThemeApplier : public ThemeApplier {
    Q_OBJECT

public:
    explicit OmarchyThemeApplier(const QString &currentStateDir = {}, const QString &themeSetCmd = {},
                                 const QString &bgSetCmd = {}, QObject *parent = nullptr);
    ~OmarchyThemeApplier() override;

    void setInitialState(const QString &themeSlug, const QString &backgroundPath) override;
    void apply(const ApplyRequest &request) override;
    bool isBusy() const override { return m_running; }
    QString appliedThemeSlug() const override { return m_appliedThemeSlug; }
    QString appliedBackgroundPath() const override { return m_appliedBackgroundPath; }

private:
    enum class Step { Idle, SettingTheme, SettingBackground };

    void startRequest(const ApplyRequest &request);
    void startBackgroundStep(const ApplyRequest &request);
    QString resolveBackgroundForApply(const ApplyRequest &request) const;
    QString currentLinkedBackground() const;
    void finishCurrent(bool succeeded);
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleProcessError(QProcess::ProcessError error);

    QString m_currentStateDir;
    QString m_themeSetCmd;
    QString m_bgSetCmd;

    QProcess m_process;
    Step m_step = Step::Idle;
    bool m_running = false;
    ApplyRequest m_active;
    std::optional<ApplyRequest> m_pending;
    std::unique_ptr<QEventLoopLocker> m_locker;

    QString m_appliedThemeSlug;
    QString m_appliedBackgroundPath;
};

// Records nothing on disk; used during offscreen screenshot captures.
class NoopThemeApplier : public ThemeApplier {
    Q_OBJECT

public:
    explicit NoopThemeApplier(QObject *parent = nullptr) : ThemeApplier(parent) {}

    void setInitialState(const QString &themeSlug, const QString &backgroundPath) override {
        m_appliedThemeSlug = themeSlug;
        m_appliedBackgroundPath = backgroundPath;
    }

    void apply(const ApplyRequest &request) override {
        m_appliedThemeSlug = request.themeSlug;
        m_appliedBackgroundPath = request.backgroundPath;
        emit applied(m_appliedThemeSlug, m_appliedBackgroundPath);
    }

    bool isBusy() const override { return false; }
    QString appliedThemeSlug() const override { return m_appliedThemeSlug; }
    QString appliedBackgroundPath() const override { return m_appliedBackgroundPath; }

private:
    QString m_appliedThemeSlug;
    QString m_appliedBackgroundPath;
};
