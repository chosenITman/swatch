#include "themeapplier.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace {

QString defaultCommand(const QString &overrideCmd, const QString &name) {
    if (!overrideCmd.isEmpty())
        return overrideCmd;
    const QString found = QStandardPaths::findExecutable(name);
    return found.isEmpty() ? name : found;
}

} // namespace

OmarchyThemeApplier::OmarchyThemeApplier(const QString &currentStateDir, const QString &themeSetCmd,
                                         const QString &bgSetCmd, QObject *parent)
    : ThemeApplier(parent),
      m_currentStateDir(currentStateDir.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current"
                                                  : currentStateDir),
      m_themeSetCmd(defaultCommand(themeSetCmd, "omarchy-theme-set")),
      m_bgSetCmd(defaultCommand(bgSetCmd, "omarchy-theme-bg-set")) {
    connect(&m_process, &QProcess::finished, this, &OmarchyThemeApplier::handleProcessFinished);
    connect(&m_process, &QProcess::errorOccurred, this, &OmarchyThemeApplier::handleProcessError);
}

OmarchyThemeApplier::~OmarchyThemeApplier() {
    m_process.disconnect();
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

void OmarchyThemeApplier::setInitialState(const QString &themeSlug, const QString &backgroundPath) {
    m_appliedThemeSlug = themeSlug;
    m_appliedBackgroundPath = backgroundPath;
}

void OmarchyThemeApplier::apply(const ApplyRequest &request) {
    if (request.themeSlug.isEmpty())
        return;

    // A final commit or revert keeps the event loop alive until finished so
    // closing the window never kills the theme switch partway through.
    if (request.keepAliveOnExit && !m_locker)
        m_locker = std::make_unique<QEventLoopLocker>();

    if (m_running) {
        m_pending = request;
        return;
    }

    startRequest(request);
}

void OmarchyThemeApplier::startRequest(const ApplyRequest &request) {
    m_active = request;
    const bool themeChanged = request.themeSlug != m_appliedThemeSlug;
    const bool bgChanged = !request.backgroundPath.isEmpty() && request.backgroundPath != m_appliedBackgroundPath;

    if (!themeChanged && !bgChanged) {
        emit applied(m_appliedThemeSlug, m_appliedBackgroundPath);
        if (!m_pending.has_value())
            m_locker.reset();
        return;
    }

    if (!m_running) {
        m_running = true;
        emit busyChanged(true);
    }

    if (themeChanged) {
        m_step = Step::SettingTheme;
        m_process.start(m_themeSetCmd, {request.themeSlug});
    } else {
        startBackgroundStep(request);
    }
}

void OmarchyThemeApplier::startBackgroundStep(const ApplyRequest &request) {
    if (request.backgroundPath.isEmpty()) {
        finishCurrent(true);
        return;
    }

    const QString target = resolveBackgroundForApply(request);
    if (target.isEmpty()) {
        finishCurrent(true);
        return;
    }

    const QString currentBg = currentLinkedBackground();
    const QString canonicalTarget = QFileInfo(target).canonicalFilePath();
    if (!currentBg.isEmpty() && (currentBg == target || (!canonicalTarget.isEmpty() && currentBg == canonicalTarget))) {
        m_appliedBackgroundPath = request.backgroundPath;
        finishCurrent(true);
        return;
    }

    m_step = Step::SettingBackground;
    m_process.start(m_bgSetCmd, {target});
}

QString OmarchyThemeApplier::resolveBackgroundForApply(const ApplyRequest &request) const {
    if (request.backgroundPath.isEmpty())
        return {};
    if (request.backgroundFromUserDir)
        return request.backgroundPath;

    // Prefer the staged copy under current/theme/backgrounds so omarchy's own
    // background cycler recognizes it as the active backdrop.
    const QString staged = m_currentStateDir + "/theme/backgrounds/" + QFileInfo(request.backgroundPath).fileName();
    if (QFileInfo::exists(staged))
        return staged;
    return request.backgroundPath;
}

QString OmarchyThemeApplier::currentLinkedBackground() const {
    const QFileInfo linkInfo(m_currentStateDir + "/background");
    if (!linkInfo.exists() && !linkInfo.isSymLink())
        return {};
    const QString canonical = linkInfo.canonicalFilePath();
    return canonical.isEmpty() ? linkInfo.symLinkTarget() : canonical;
}

void OmarchyThemeApplier::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    const QString stderrText = QString::fromUtf8(m_process.readAllStandardError()).trimmed();
    const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0;

    if (!ok) {
        const QString kind = m_step == Step::SettingTheme ? QStringLiteral("themeSet") : QStringLiteral("bgSet");
        const QString detail = stderrText.isEmpty() ? QString::number(exitCode) : stderrText;
        emit failed(kind, detail);
        finishCurrent(false);
        return;
    }

    if (m_step == Step::SettingTheme) {
        m_appliedThemeSlug = m_active.themeSlug;
        m_appliedBackgroundPath = currentLinkedBackground();
        // If the user already scrolled onward while the theme switched, jump
        // straight to the latest request rather than setting a stale backdrop.
        if (m_pending.has_value()) {
            const ApplyRequest next = *m_pending;
            m_pending.reset();
            startRequest(next);
            return;
        }
        startBackgroundStep(m_active);
        return;
    }

    if (m_step == Step::SettingBackground) {
        m_appliedBackgroundPath = m_active.backgroundPath;
        finishCurrent(true);
    }
}

void OmarchyThemeApplier::handleProcessError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart)
        return;
    const QString kind = m_step == Step::SettingTheme ? QStringLiteral("themeSet") : QStringLiteral("bgSet");
    const QString cmd = m_step == Step::SettingTheme ? m_themeSetCmd : m_bgSetCmd;
    emit failed(kind, cmd);
    finishCurrent(false);
}

void OmarchyThemeApplier::finishCurrent(bool succeeded) {
    m_step = Step::Idle;
    if (succeeded)
        emit applied(m_appliedThemeSlug, m_appliedBackgroundPath);

    if (m_pending.has_value()) {
        const ApplyRequest next = *m_pending;
        m_pending.reset();
        startRequest(next);
        return;
    }

    m_running = false;
    m_locker.reset();
    emit busyChanged(false);
}
