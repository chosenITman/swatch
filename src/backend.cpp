#include "backend.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMap>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

#include "theme.h"

namespace {

const QSet<QString> &imageExtensions() {
    static const QSet<QString> exts{"jpg", "jpeg", "png", "gif", "bmp", "webp"};
    return exts;
}

const QSet<QString> &videoExtensions() {
    static const QSet<QString> exts{"mp4", "m4v", "mov", "webm", "mkv", "avi"};
    return exts;
}

// Index a theme's backgrounds/<subdir> once per directory (stem -> file path)
// so backdrop discovery does O(1) lookups instead of probing every extension
// per wallpaper image.
void indexVideoDir(const QString &dirPath, QHash<QString, QString> &out) {
    const QDir dir(dirPath);
    if (!dir.exists())
        return;
    const auto files = dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo &info : files) {
        if (info.fileName().startsWith('.'))
            continue;
        if (!videoExtensions().contains(info.suffix().toLower()))
            continue;
        const QString stem = info.completeBaseName();
        if (!stem.isEmpty())
            out.insert(stem, info.absoluteFilePath());
    }
}

QString readTrimmedFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

QString titleCaseWords(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    bool startOfWord = true;
    for (const QChar ch : raw) {
        if (ch == '-' || ch == '_' || ch.isSpace()) {
            if (!out.isEmpty() && out.back() != ' ')
                out.append(' ');
            startOfWord = true;
        } else if (startOfWord) {
            out.append(ch.toUpper());
            startOfWord = false;
        } else {
            out.append(ch);
        }
    }
    return out.trimmed();
}

QString resolveStockThemesDir() {
    const QString omarchyPath = qEnvironmentVariable("OMARCHY_PATH");
    if (!omarchyPath.isEmpty() && QDir(omarchyPath + "/themes").exists())
        return omarchyPath + "/themes";
    return QStringLiteral("/usr/share/omarchy/themes");
}

} // namespace

Backend::Config Backend::defaultConfig() {
    Config cfg;
    cfg.userThemesDir = QDir::homePath() + "/.config/omarchy/themes";
    cfg.stockThemesDir = resolveStockThemesDir();
    cfg.userBackgroundsDir = QDir::homePath() + "/.config/omarchy/backgrounds";
    cfg.currentStateDir = QDir::homePath() + "/.local/state/omarchy/current";
    const QString cacheBase = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    cfg.thumbnailCacheDir = (cacheBase.isEmpty() ? QDir::tempPath() + "/swatch" : cacheBase) + "/thumbs";
    cfg.themeAvailableCmd = QStandardPaths::findExecutable("omarchy-theme-available");
    cfg.ffmpegCmd = QStandardPaths::findExecutable("ffmpeg");
    return cfg;
}

QString Backend::formatThemeName(const QString &slug) {
    return titleCaseWords(slug);
}

QString Backend::formatBackdropName(const QString &fileName) {
    const QString base = QFileInfo(fileName).completeBaseName();
    return titleCaseWords(base.isEmpty() ? fileName : base);
}

bool Backend::isVideoFile(const QString &fileName) {
    return videoExtensions().contains(QFileInfo(fileName).suffix().toLower());
}

bool Backend::isMediaFile(const QString &fileName) {
    const QString ext = QFileInfo(fileName).suffix().toLower();
    return imageExtensions().contains(ext) || videoExtensions().contains(ext);
}

Backend::Backend(QObject *parent)
    : Backend(defaultConfig(),
              qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")
                  ? std::unique_ptr<ThemeApplier>(std::make_unique<NoopThemeApplier>())
                  : std::unique_ptr<ThemeApplier>(std::make_unique<OmarchyThemeApplier>()),
              qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")
                  ? std::unique_ptr<BackdropScheduler>(std::make_unique<NoopBackdropScheduler>())
                  : std::unique_ptr<BackdropScheduler>(std::make_unique<SystemdBackdropScheduler>()),
              parent) {}

Backend::Backend(const Config &config, std::unique_ptr<ThemeApplier> applier,
                 std::unique_ptr<BackdropScheduler> scheduler, QObject *parent)
    : QObject(parent),
      m_config(config),
      m_applier(applier ? std::move(applier) : std::make_unique<NoopThemeApplier>()),
      m_scheduler(scheduler ? std::move(scheduler) : std::make_unique<NoopBackdropScheduler>()),
      m_livePreview(config.livePreviewDefault) {
    m_applier->setParent(this);
    m_scheduler->setParent(this);
    m_initialSchedule = m_scheduler->readInitialState();
    m_schedule = m_initialSchedule;

    m_applyDebounce.setSingleShot(true);
    connect(&m_applyDebounce, &QTimer::timeout, this, [this] { applyCurrent(false); });

    m_videoStartDebounce.setSingleShot(true);
    connect(&m_videoStartDebounce, &QTimer::timeout, this, [this] {
        if (m_exiting || !currentBackdropIsVideo())
            return;
        m_videoSettled = true;
        ensureVideoProxyForCurrentSlide();
        emit currentChanged();
    });

    connect(m_applier.get(), &ThemeApplier::busyChanged, this, &Backend::busyChanged);
    connect(m_applier.get(), &ThemeApplier::applied, this, [this](const QString &, const QString &) {
        emit appliedStateChanged();
    });
    connect(m_applier.get(), &ThemeApplier::failed, this, [this](const QString &kind, const QString &detail) {
        m_errorKind = kind;
        m_errorDetail = detail;
        emit errorChanged();
    });

    connect(m_scheduler.get(), &BackdropScheduler::busyChanged, this, &Backend::busyChanged);
    connect(m_scheduler.get(), &BackdropScheduler::applied, this, [this](const ScheduleState &) {
        emit appliedStateChanged();
    });
    connect(m_scheduler.get(), &BackdropScheduler::failed, this, [this](const QString &kind, const QString &detail) {
        m_errorKind = kind;
        m_errorDetail = detail;
        emit errorChanged();
    });

    connect(&m_thumbProcess, &QProcess::finished, this, &Backend::finishThumbJob);
    connect(&m_thumbProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_thumbRunning) {
            m_thumbFailed.insert(m_activeThumbJob.videoPath);
            m_thumbPending.remove(m_activeThumbJob.videoPath);
            m_thumbRunning = false;
            startNextThumbJob();
        }
    });

    connect(&m_proxyProcess, &QProcess::finished, this, &Backend::finishProxyJob);
    connect(&m_proxyProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_proxyRunning) {
            m_proxyFailed.insert(m_activeProxyVideo);
            m_proxyRunning = false;
            m_activeProxyVideo.clear();
            m_activeProxyTarget.clear();
            emit currentChanged();
        }
    });

    reload();
}

Backend::~Backend() {
    m_applyDebounce.stop();
    m_videoStartDebounce.stop();
    m_thumbProcess.disconnect();
    if (m_thumbProcess.state() != QProcess::NotRunning) {
        m_thumbProcess.kill();
        m_thumbProcess.waitForFinished(1000);
    }
    m_proxyProcess.disconnect();
    if (m_proxyProcess.state() != QProcess::NotRunning) {
        m_proxyProcess.kill();
        m_proxyProcess.waitForFinished(1000);
    }
}

void Backend::reload() {
    const QString prevSlug = currentThemeSlug();
    const QString prevBgPath = (hasSlides() && m_slides[m_currentSlideIndex].backdropIndex >= 0)
                                   ? m_themes[m_slides[m_currentSlideIndex].themeIndex]
                                         .backdrops[m_slides[m_currentSlideIndex].backdropIndex]
                                         .path
                                   : QString();
    const QString prevVideoPath = activeVideoPathForCurrentSlide();

    m_thumbPathCache.clear();
    m_proxyPathCache.clear();
    discoverThemes();

    const QString activeSlug = readTrimmedFile(m_config.currentStateDir + "/theme.name");
    const QFileInfo activeBgLink(m_config.currentStateDir + "/background");
    const QString activeBgCanonical =
        (activeBgLink.exists() || activeBgLink.isSymLink())
            ? (activeBgLink.canonicalFilePath().isEmpty() ? activeBgLink.symLinkTarget()
                                                          : activeBgLink.canonicalFilePath())
            : QString();
    const QString activeBgFileName = activeBgCanonical.isEmpty() ? QString() : QFileInfo(activeBgCanonical).fileName();

    auto findSlide = [&](const QString &slug, const QString &bgPath, const QString &bgFileName) -> int {
        if (slug.isEmpty())
            return -1;
        int firstForTheme = -1;
        int filenameMatch = -1;
        const QString canonicalBg = bgPath.isEmpty() ? QString() : QFileInfo(bgPath).canonicalFilePath();
        for (int i = 0; i < m_slides.size(); ++i) {
            const Slide &s = m_slides[i];
            const ThemeEntry &t = m_themes[s.themeIndex];
            if (t.slug != slug)
                continue;
            if (firstForTheme < 0)
                firstForTheme = i;
            if (s.backdropIndex < 0)
                continue;
            const BackdropEntry &b = t.backdrops[s.backdropIndex];
            if (!bgPath.isEmpty()) {
                if (b.path == bgPath)
                    return i;
                if (!canonicalBg.isEmpty() && QFileInfo(b.path).canonicalFilePath() == canonicalBg)
                    return i;
            }
            if (filenameMatch < 0 && !bgFileName.isEmpty() && QFileInfo(b.path).fileName() == bgFileName)
                filenameMatch = i;
        }
        return filenameMatch >= 0 ? filenameMatch : firstForTheme;
    };

    int targetSlide = -1;
    if (!m_initialRecorded) {
        targetSlide = findSlide(activeSlug, activeBgCanonical, activeBgFileName);
        if (targetSlide < 0 && !m_slides.isEmpty())
            targetSlide = 0;

        m_initialRecorded = true;
        m_initialSlideIndex = targetSlide >= 0 ? targetSlide : 0;
        if (targetSlide >= 0) {
            const Slide &s = m_slides[targetSlide];
            const ThemeEntry &t = m_themes[s.themeIndex];
            m_initialThemeSlug = activeSlug.isEmpty() ? t.slug : activeSlug;
            if (s.backdropIndex >= 0) {
                m_initialBackgroundPath = t.backdrops[s.backdropIndex].path;
                m_initialBackgroundFromUserDir = t.backdrops[s.backdropIndex].fromUserBgDir;
            } else {
                m_initialBackgroundPath = activeBgCanonical;
                m_initialBackgroundFromUserDir = false;
            }
        } else {
            m_initialThemeSlug = activeSlug;
            m_initialBackgroundPath = activeBgCanonical;
            m_initialBackgroundFromUserDir = false;
        }
        m_applier->setInitialState(m_initialThemeSlug, m_initialBackgroundPath);
    } else {
        targetSlide = findSlide(prevSlug, prevBgPath, prevBgPath.isEmpty() ? QString() : QFileInfo(prevBgPath).fileName());
        if (targetSlide < 0)
            targetSlide = findSlide(activeSlug, activeBgCanonical, activeBgFileName);
        if (targetSlide < 0 && !m_slides.isEmpty())
            targetSlide = 0;
        const int newInitial = findSlide(m_initialThemeSlug, m_initialBackgroundPath,
                                         m_initialBackgroundPath.isEmpty() ? QString()
                                                                           : QFileInfo(m_initialBackgroundPath).fileName());
        m_initialSlideIndex = newInitial >= 0 ? newInitial : 0;
    }

    m_currentSlideIndex = targetSlide;
    const QString newVideoPath = activeVideoPathForCurrentSlide();
    if (newVideoPath.isEmpty() || newVideoPath != prevVideoPath) {
        m_currentVideoCompleted = false;
        m_currentVideoFailed = false;
        m_currentIntroFinished = false;
        m_videoSettled = false;
    }
    ensureVideoThumbnailsForCurrentTheme();
    scheduleVideoStart();
    emit slidesChanged();
    emit themesChanged();
    emit currentChanged();
    emit filmstripChanged();
    emit appliedStateChanged();
}

bool Backend::isHardwareThemeAvailable(const QString &slug) const {
    if (m_config.themeAvailableCmd.isEmpty())
        return false;
    QProcess proc;
    proc.start(m_config.themeAvailableCmd, {slug});
    if (!proc.waitForFinished(1000)) {
        proc.kill();
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

void Backend::discoverThemes() {
    m_themes.clear();
    m_slides.clear();

    QSet<QString> userSlugs;
    QSet<QString> allSlugs;

    auto scanDir = [&](const QString &dirPath, bool isUser) {
        const QDir dir(dirPath);
        if (!dir.exists())
            return;
        const auto entries = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable);
        for (const QFileInfo &info : entries) {
            const QString slug = info.fileName();
            if (slug.startsWith('.'))
                continue;
            if (!isUser && QFileInfo::exists(info.filePath() + "/hardware") && !userSlugs.contains(slug)) {
                if (!isHardwareThemeAvailable(slug))
                    continue;
            }
            if (isUser)
                userSlugs.insert(slug);
            allSlugs.insert(slug);
        }
    };

    scanDir(m_config.userThemesDir, true);
    scanDir(m_config.stockThemesDir, false);

    QStringList sortedSlugs = allSlugs.values();
    std::sort(sortedSlugs.begin(), sortedSlugs.end(), [](const QString &a, const QString &b) {
        return QString::compare(a, b, Qt::CaseInsensitive) < 0;
    });

    for (const QString &slug : sortedSlugs) {
        const QString userDir = m_config.userThemesDir + "/" + slug;
        const QString stockDir = m_config.stockThemesDir + "/" + slug;

        ThemeEntry entry;
        entry.slug = slug;
        entry.displayName = formatThemeName(slug);
        entry.isCustom = userSlugs.contains(slug);

        const QString userColors = userDir + "/colors.toml";
        const QString stockColors = stockDir + "/colors.toml";
        const QString colorsPath = QFileInfo::exists(userColors) ? userColors : stockColors;
        const Theme::Palette palette = Theme::readThemeColors(colorsPath);

        auto pick = [&](const QString &key, const QColor &fallback) {
            return palette.colors.value(key, fallback);
        };
        entry.isLight = palette.colors.isEmpty() ? false : palette.light;
        entry.background = pick("background", QColor("#0e0e10"));
        entry.foreground = pick("foreground", QColor("#e6e6e9"));
        entry.accent = pick("accent", QColor("#FFD60A"));
        entry.accentForeground = Theme::contrastOn(entry.accent);
        entry.selection = pick("selection", QColor("#3a3a40"));

        const QStringList swatchKeys = {"red", "green", "yellow", "blue", "magenta", "cyan"};
        const QList<QColor> swatchDefaults = {QColor("#f7768e"), QColor("#9ece6a"), QColor("#e0af68"),
                                              QColor("#7aa2f7"), QColor("#bb9af7"), QColor("#7dcfff")};
        for (int i = 0; i < swatchKeys.size(); ++i)
            entry.swatches.append(pick(swatchKeys[i], swatchDefaults[i]));

        // Merge theme backgrounds with user overlay winning on matching
        // filenames, plus extra user backgrounds from ~/.config/omarchy/backgrounds/<slug>.
        QMap<QString, BackdropEntry> themeBackdrops;
        QHash<QString, QString> overlayIntros;
        QHash<QString, QString> overlayLoops;
        indexVideoDir(userDir + "/backgrounds/intros", overlayIntros);
        indexVideoDir(userDir + "/backgrounds/loops", overlayLoops);

        auto collectBgDir = [&](const QString &bgDirPath, bool fromUserBgDir, const QHash<QString, QString> *extraIntros,
                                const QHash<QString, QString> *extraLoops, QMap<QString, BackdropEntry> &target) {
            const QDir bgDir(bgDirPath);
            if (!bgDir.exists())
                return;
            QHash<QString, QString> localIntros;
            QHash<QString, QString> localLoops;
            indexVideoDir(bgDirPath + "/intros", localIntros);
            indexVideoDir(bgDirPath + "/loops", localLoops);

            const auto files = bgDir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
            for (const QFileInfo &info : files) {
                if (info.fileName().startsWith('.') || !isMediaFile(info.fileName()))
                    continue;
                BackdropEntry b;
                b.path = info.absoluteFilePath();
                b.displayName = formatBackdropName(info.fileName());
                b.fromUserBgDir = fromUserBgDir;
                if (isVideoFile(info.fileName())) {
                    b.isVideo = true;
                    b.loopPath = b.path;
                } else {
                    const QString stem = info.completeBaseName();
                    const QString intro = (extraIntros && extraIntros->contains(stem))
                                              ? extraIntros->value(stem)
                                              : localIntros.value(stem);
                    const QString loop = (extraLoops && extraLoops->contains(stem))
                                             ? extraLoops->value(stem)
                                             : localLoops.value(stem);
                    if (!intro.isEmpty() || !loop.isEmpty()) {
                        b.isVideo = true;
                        b.introPath = intro;
                        b.loopPath = loop;
                    }
                }
                target.insert(info.fileName(), b);
            }
        };

        QMap<QString, BackdropEntry> extraBackdrops;
        collectBgDir(m_config.userBackgroundsDir + "/" + slug, true, nullptr, nullptr, extraBackdrops);
        collectBgDir(stockDir + "/backgrounds", false, &overlayIntros, &overlayLoops, themeBackdrops);
        collectBgDir(userDir + "/backgrounds", false, nullptr, nullptr, themeBackdrops);

        QSet<QString> seenCanonical;
        auto appendSorted = [&](const QMap<QString, BackdropEntry> &map) {
            QStringList keys = map.keys();
            std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
                return QString::compare(a, b, Qt::CaseInsensitive) < 0;
            });
            for (const QString &key : keys) {
                const BackdropEntry &b = map.value(key);
                const QString canon = QFileInfo(b.path).canonicalFilePath();
                const QString dedupKey = canon.isEmpty() ? b.path : canon;
                if (seenCanonical.contains(dedupKey))
                    continue;
                seenCanonical.insert(dedupKey);
                entry.backdrops.append(b);
            }
        };
        appendSorted(extraBackdrops);
        appendSorted(themeBackdrops);

        entry.firstSlideIndex = m_slides.size();
        const int themeIdx = m_themes.size();
        if (entry.backdrops.isEmpty()) {
            m_slides.append(Slide{themeIdx, -1});
        } else {
            for (int b = 0; b < entry.backdrops.size(); ++b)
                m_slides.append(Slide{themeIdx, b});
        }
        m_themes.append(entry);
    }
}

int Backend::currentThemeIndex() const {
    return hasSlides() ? m_slides[m_currentSlideIndex].themeIndex : -1;
}

QString Backend::currentThemeSlug() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].slug : QString();
}

QString Backend::currentThemeName() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].displayName : QString();
}

bool Backend::currentThemeIsCustom() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].isCustom : false;
}

bool Backend::currentThemeIsLight() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].isLight : false;
}

QString Backend::previousThemeName() const {
    if (m_themes.size() <= 1)
        return {};
    const int idx = currentThemeIndex();
    const int prev = (idx - 1 + m_themes.size()) % m_themes.size();
    return m_themes[prev].displayName;
}

QString Backend::nextThemeName() const {
    if (m_themes.size() <= 1)
        return {};
    const int idx = currentThemeIndex();
    const int next = (idx + 1) % m_themes.size();
    return m_themes[next].displayName;
}

int Backend::backdropCount() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].backdrops.size() : 0;
}

int Backend::currentBackdropIndex() const {
    return hasSlides() ? m_slides[m_currentSlideIndex].backdropIndex : -1;
}

QString Backend::currentBackdropName() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return {};
    return m_themes[tIdx].backdrops[bIdx].displayName;
}

QUrl Backend::currentBackdropUrl() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return {};
    return previewUrlForBackdrop(m_themes[tIdx].backdrops[bIdx]);
}

QString Backend::activeVideoPathForCurrentSlide() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return {};
    const BackdropEntry &b = m_themes[tIdx].backdrops[bIdx];
    if (!m_currentIntroFinished && !b.introPath.isEmpty())
        return b.introPath;
    return b.loopPath;
}

QString Backend::nextProxyNeededForCurrentSlide() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return {};
    const BackdropEntry &b = m_themes[tIdx].backdrops[bIdx];
    auto needsProxy = [&](const QString &path) {
        return !path.isEmpty() && !m_proxyFailed.contains(path) && !QFileInfo::exists(videoProxyPath(path));
    };
    if (!m_currentIntroFinished && needsProxy(b.introPath))
        return b.introPath;
    if (needsProxy(b.loopPath))
        return b.loopPath;
    return {};
}

QUrl Backend::currentBackdropVideoUrl() const {
    if (!m_videoSettled)
        return {};
    const QString activePath = activeVideoPathForCurrentSlide();
    if (activePath.isEmpty())
        return {};
    // Serve a cached 960px H.264 preview proxy when ffmpeg is available so 4K
    // wallpaper videos play smoothly even on software decode alongside the
    // desktop wallpaper engine.
    if (m_config.ffmpegCmd.isEmpty() || m_proxyFailed.contains(activePath))
        return QUrl::fromLocalFile(activePath);
    const QString proxy = videoProxyPath(activePath);
    if (QFileInfo::exists(proxy))
        return QUrl::fromLocalFile(proxy);
    return {};
}

bool Backend::currentBackdropIsVideo() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return false;
    return m_themes[tIdx].backdrops[bIdx].isVideo;
}

int Backend::currentBackdropVideoMaxLoops() const {
    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    if (tIdx < 0 || bIdx < 0)
        return 4;
    const BackdropEntry &b = m_themes[tIdx].backdrops[bIdx];
    if (!m_currentIntroFinished && !b.introPath.isEmpty())
        return 1;
    return 4;
}

bool Backend::videoPlaybackEnabled() const {
    if (m_config.forceVideoPlayback)
        return true;
    return QGuiApplication::platformName() != QStringLiteral("offscreen")
           && !qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
}

bool Backend::videoPreparing() const {
    if (!m_videoSettled || !videoPlaybackEnabled() || !currentBackdropIsVideo())
        return false;
    return m_proxyRunning && currentBackdropVideoUrl().isEmpty();
}

void Backend::markCurrentVideoCompleted(const QUrl &source) {
    finishCurrentVideo(source, false);
}

void Backend::markCurrentVideoPlaybackFailed(const QUrl &source) {
    finishCurrentVideo(source, true);
}

void Backend::finishCurrentVideo(const QUrl &source, bool failed) {
    if (source.isEmpty() || source != currentBackdropVideoUrl())
        return;

    if (failed)
        m_currentVideoFailed = true;
    else
        m_currentVideoCompleted = true;

    const int tIdx = currentThemeIndex();
    const int bIdx = currentBackdropIndex();
    bool chainedToLoop = false;
    if (tIdx >= 0 && bIdx >= 0) {
        const BackdropEntry &b = m_themes[tIdx].backdrops[bIdx];
        if (!m_currentIntroFinished && !b.introPath.isEmpty() && !b.loopPath.isEmpty()) {
            m_currentIntroFinished = true;
            chainedToLoop = true;
        }
    }

    if (chainedToLoop) {
        ensureVideoProxyForCurrentSlide();
        emit currentChanged();
    }
}

QColor Backend::previewBackground() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].background : QColor("#0e0e10");
}

QColor Backend::previewForeground() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].foreground : QColor("#e6e6e9");
}

QColor Backend::previewAccent() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].accent : QColor("#FFD60A");
}

QColor Backend::previewAccentForeground() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].accentForeground : QColor("black");
}

QColor Backend::previewSelection() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].selection : QColor("#3a3a40");
}

QVariantList Backend::previewSwatches() const {
    const int idx = currentThemeIndex();
    return idx >= 0 ? m_themes[idx].swatches : QVariantList();
}

QVariantList Backend::currentThemeBackdrops() const {
    QVariantList result;
    const int tIdx = currentThemeIndex();
    if (tIdx < 0)
        return result;
    const ThemeEntry &theme = m_themes[tIdx];
    const int curB = currentBackdropIndex();
    for (int i = 0; i < theme.backdrops.size(); ++i) {
        const BackdropEntry &b = theme.backdrops[i];
        QVariantMap item;
        item.insert("slideIndex", theme.firstSlideIndex + i);
        item.insert("name", b.displayName);
        item.insert("previewUrl", previewUrlForBackdrop(b));
        item.insert("isVideo", b.isVideo);
        item.insert("isCurrent", i == curB);
        result.append(item);
    }
    return result;
}

QVariantList Backend::themes() const {
    QVariantList result;
    result.reserve(m_themes.size());
    for (int i = 0; i < m_themes.size(); ++i) {
        const ThemeEntry &t = m_themes[i];
        QUrl previewUrl;
        bool hasVideo = false;
        for (const BackdropEntry &b : t.backdrops) {
            if (b.isVideo)
                hasVideo = true;
            if (previewUrl.isEmpty())
                previewUrl = previewUrlForBackdrop(b);
        }
        QVariantMap item;
        item.insert("themeIndex", i);
        item.insert("slideIndex", t.firstSlideIndex);
        item.insert("slug", t.slug);
        item.insert("name", t.displayName);
        item.insert("isCustom", t.isCustom);
        item.insert("isLight", t.isLight);
        item.insert("backdropCount", t.backdrops.size());
        item.insert("hasVideo", hasVideo);
        item.insert("previewUrl", previewUrl);
        item.insert("background", t.background);
        item.insert("foreground", t.foreground);
        item.insert("accent", t.accent);
        item.insert("swatches", t.swatches);
        result.append(item);
    }
    return result;
}

void Backend::setLivePreview(bool enabled) {
    if (m_livePreview == enabled)
        return;
    m_livePreview = enabled;
    emit livePreviewChanged();
    if (m_livePreview) {
        scheduleLiveApply();
    } else {
        m_applyDebounce.stop();
    }
}

bool Backend::isCustomRotationInterval() const {
    const int mins = m_schedule.intervalMinutes;
    return mins > 0 && mins != 60 && mins != 360 && mins != 720;
}

bool Backend::busy() const {
    return (m_applier && m_applier->isBusy()) || (m_scheduler && m_scheduler->isBusy());
}

bool Backend::hasChanges() const {
    const bool themeChanged =
        m_liveAppliedAtLeastOnce && m_applier
        && (m_applier->appliedThemeSlug() != m_initialThemeSlug
            || m_applier->appliedBackgroundPath() != m_initialBackgroundPath);
    const bool scheduleChangedNow =
        m_scheduler && (m_schedule != m_initialSchedule || m_scheduler->appliedState() != m_initialSchedule);
    return themeChanged || scheduleChangedNow;
}

void Backend::nextSlide() {
    if (m_slides.size() <= 1)
        return;
    setCurrentSlideInternal((m_currentSlideIndex + 1) % m_slides.size(), true);
}

void Backend::previousSlide() {
    if (m_slides.size() <= 1)
        return;
    setCurrentSlideInternal((m_currentSlideIndex - 1 + m_slides.size()) % m_slides.size(), true);
}

void Backend::nextTheme() {
    if (m_themes.size() <= 1)
        return;
    const int nextIdx = (currentThemeIndex() + 1) % m_themes.size();
    setCurrentSlideInternal(m_themes[nextIdx].firstSlideIndex, true);
}

void Backend::previousTheme() {
    if (m_themes.size() <= 1)
        return;
    const int prevIdx = (currentThemeIndex() - 1 + m_themes.size()) % m_themes.size();
    setCurrentSlideInternal(m_themes[prevIdx].firstSlideIndex, true);
}

void Backend::selectSlide(int index) {
    if (index < 0 || index >= m_slides.size() || index == m_currentSlideIndex)
        return;
    setCurrentSlideInternal(index, true);
}

void Backend::selectTheme(int themeIndex) {
    if (themeIndex < 0 || themeIndex >= m_themes.size())
        return;
    const int target = m_themes[themeIndex].firstSlideIndex;
    if (target == m_currentSlideIndex)
        return;
    setCurrentSlideInternal(target, true);
}

void Backend::ensureThemeGridThumbnails() {
    if (m_config.ffmpegCmd.isEmpty())
        return;
    for (const ThemeEntry &t : m_themes) {
        if (t.backdrops.isEmpty())
            continue;
        const BackdropEntry &first = t.backdrops.first();
        if (first.isVideo && first.loopPath == first.path)
            queueVideoThumbnail(first.path, false);
    }
}

void Backend::goToInitial() {
    if (!hasSlides() || m_currentSlideIndex == m_initialSlideIndex)
        return;
    setCurrentSlideInternal(m_initialSlideIndex, true);
}

void Backend::toggleLivePreview() {
    setLivePreview(!m_livePreview);
}

void Backend::setRotationIntervalMinutes(int minutes) {
    const int normalized = BackdropScheduler::normalizeIntervalMinutes(minutes);
    if (m_schedule.intervalMinutes == normalized)
        return;
    m_schedule.intervalMinutes = normalized;
    clearError();
    emit scheduleChanged();
    if (m_scheduler)
        m_scheduler->apply(m_schedule, false);
    emit appliedStateChanged();
}

void Backend::setRotateOnNextBoot(bool enabled) {
    if (m_schedule.rotateOnNextBoot == enabled)
        return;
    m_schedule.rotateOnNextBoot = enabled;
    clearError();
    emit scheduleChanged();
    if (m_scheduler)
        m_scheduler->apply(m_schedule, false);
    emit appliedStateChanged();
}

void Backend::toggleRotateOnNextBoot() {
    setRotateOnNextBoot(!m_schedule.rotateOnNextBoot);
}

void Backend::keepAndExit() {
    if (m_exiting)
        return;
    m_exiting = true;
    m_applyDebounce.stop();
    m_videoStartDebounce.stop();
    if (hasSlides())
        applyCurrent(true);
    if (m_scheduler && (m_scheduler->isBusy() || m_scheduler->appliedState() != m_schedule))
        m_scheduler->apply(m_schedule, true);
    emit exitRequested();
}

void Backend::cancelAndExit() {
    if (m_exiting)
        return;
    m_exiting = true;
    m_applyDebounce.stop();
    m_videoStartDebounce.stop();
    revertToInitial(true);
    emit exitRequested();
}

void Backend::cancelOnWindowClose() {
    if (m_exiting)
        return;
    m_exiting = true;
    m_applyDebounce.stop();
    m_videoStartDebounce.stop();
    revertToInitial(true);
}

void Backend::scheduleVideoStart() {
    m_videoStartDebounce.stop();
    if (m_proxyRunning && !m_proxyCancelling && activeVideoPathForCurrentSlide() != m_activeProxyVideo) {
        m_proxyCancelling = true;
        m_proxyProcess.kill();
    }
    if (!currentBackdropIsVideo()) {
        m_videoSettled = false;
        return;
    }
    if (m_videoSettled) {
        ensureVideoProxyForCurrentSlide();
        return;
    }
    if (m_config.videoStartDebounceMs <= 0) {
        m_videoSettled = true;
        ensureVideoProxyForCurrentSlide();
    } else {
        m_videoStartDebounce.start(m_config.videoStartDebounceMs);
    }
}

void Backend::setCurrentSlideInternal(int index, bool scheduleApply) {
    if (index < 0 || index >= m_slides.size())
        return;
    const int oldTheme = currentThemeIndex();
    m_currentSlideIndex = index;
    m_currentVideoCompleted = false;
    m_currentVideoFailed = false;
    m_currentIntroFinished = false;
    m_videoSettled = false;
    clearError();
    if (oldTheme != currentThemeIndex())
        ensureVideoThumbnailsForCurrentTheme();
    scheduleVideoStart();
    emit currentChanged();
    emit filmstripChanged();
    if (scheduleApply && m_livePreview)
        scheduleLiveApply();
}

void Backend::scheduleLiveApply() {
    if (!hasSlides() || m_exiting)
        return;
    const bool sameTheme = m_applier && currentThemeSlug() == m_applier->appliedThemeSlug();
    const int interval = sameTheme ? m_config.backdropDebounceMs : m_config.liveDebounceMs;
    if (interval <= 0) {
        m_applyDebounce.stop();
        applyCurrent(false);
    } else {
        m_applyDebounce.start(interval);
    }
}

void Backend::applyCurrent(bool keepAliveOnExit) {
    if (!hasSlides() || !m_applier)
        return;
    const Slide &s = m_slides[m_currentSlideIndex];
    const ThemeEntry &t = m_themes[s.themeIndex];
    ApplyRequest req;
    req.themeSlug = t.slug;
    if (s.backdropIndex >= 0) {
        req.backgroundPath = t.backdrops[s.backdropIndex].path;
        req.backgroundFromUserDir = t.backdrops[s.backdropIndex].fromUserBgDir;
    }
    req.keepAliveOnExit = keepAliveOnExit;
    m_liveAppliedAtLeastOnce = true;
    m_applier->apply(req);
    emit appliedStateChanged();
}

void Backend::revertToInitial(bool keepAliveOnExit) {
    if (m_applier && !m_initialThemeSlug.isEmpty()) {
        const bool themeChanged =
            m_liveAppliedAtLeastOnce
            && (m_applier->appliedThemeSlug() != m_initialThemeSlug
                || m_applier->appliedBackgroundPath() != m_initialBackgroundPath);
        if (themeChanged || m_applier->isBusy()) {
            ApplyRequest req;
            req.themeSlug = m_initialThemeSlug;
            req.backgroundPath = m_initialBackgroundPath;
            req.backgroundFromUserDir = m_initialBackgroundFromUserDir;
            req.keepAliveOnExit = keepAliveOnExit;
            m_applier->apply(req);
        }
    }
    if (m_scheduler && (m_schedule != m_initialSchedule || m_scheduler->appliedState() != m_initialSchedule
                        || m_scheduler->isBusy())) {
        m_schedule = m_initialSchedule;
        emit scheduleChanged();
        m_scheduler->apply(m_initialSchedule, keepAliveOnExit);
    }
    emit appliedStateChanged();
}

void Backend::clearError() {
    if (m_errorKind.isEmpty() && m_errorDetail.isEmpty())
        return;
    m_errorKind.clear();
    m_errorDetail.clear();
    emit errorChanged();
}

QString Backend::videoThumbnailPath(const QString &videoPath) const {
    if (const auto it = m_thumbPathCache.constFind(videoPath); it != m_thumbPathCache.constEnd())
        return *it;
    const QFileInfo info(videoPath);
    const QString canonical = info.canonicalFilePath();
    const QString key = QString("%1|%2|%3")
                            .arg(canonical.isEmpty() ? videoPath : canonical)
                            .arg(info.size())
                            .arg(info.lastModified().toMSecsSinceEpoch());
    const QByteArray digest = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString path = m_config.thumbnailCacheDir + "/" + QString::fromLatin1(digest) + ".jpg";
    m_thumbPathCache.insert(videoPath, path);
    return path;
}

QString Backend::videoProxyPath(const QString &videoPath) const {
    if (const auto it = m_proxyPathCache.constFind(videoPath); it != m_proxyPathCache.constEnd())
        return *it;
    const QFileInfo info(videoPath);
    const QString canonical = info.canonicalFilePath();
    const QString key = QString("v1-960p|%1|%2|%3")
                            .arg(canonical.isEmpty() ? videoPath : canonical)
                            .arg(info.size())
                            .arg(info.lastModified().toMSecsSinceEpoch());
    const QByteArray digest = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString path = m_config.thumbnailCacheDir + "/proxies/" + QString::fromLatin1(digest) + ".mp4";
    m_proxyPathCache.insert(videoPath, path);
    return path;
}

void Backend::ensureVideoProxyForCurrentSlide() {
    if (!m_videoSettled || m_config.ffmpegCmd.isEmpty() || !videoPlaybackEnabled())
        return;
    const QString wanted = nextProxyNeededForCurrentSlide();

    if (wanted.isEmpty() || m_proxyFailed.contains(wanted))
        return;

    const QString target = videoProxyPath(wanted);
    if (QFileInfo::exists(target))
        return;

    if (m_proxyRunning && m_activeProxyVideo == wanted)
        return;

    // Abandon any stale proxy encode asynchronously so the currently viewed
    // video starts playing without blocking the GUI thread or waiting in a queue.
    if (m_proxyRunning) {
        if (!m_proxyCancelling) {
            m_proxyCancelling = true;
            m_proxyProcess.kill();
        }
        return;
    }

    QDir().mkpath(QFileInfo(target).absolutePath());
    const QString part = target + ".part.mp4";
    QFile::remove(part);
    m_activeProxyVideo = wanted;
    m_activeProxyTarget = target;
    m_proxyRunning = true;
    m_proxyCancelling = false;

    m_proxyProcess.start(m_config.ffmpegCmd,
                         {"-v", "error", "-y", "-i", wanted, "-t", "20", "-vf",
                          "scale='min(960,iw)':-2:flags=fast_bilinear,fps=24", "-c:v", "libx264", "-preset",
                          "ultrafast", "-crf", "25", "-pix_fmt", "yuv420p", "-an", "-movflags", "+faststart", part});
}

void Backend::finishProxyJob(int exitCode, QProcess::ExitStatus exitStatus) {
    const bool wasCancelling = m_proxyCancelling;
    m_proxyRunning = false;
    m_proxyCancelling = false;
    const QString finishedVideo = m_activeProxyVideo;
    const QString target = m_activeProxyTarget;
    m_activeProxyVideo.clear();
    m_activeProxyTarget.clear();

    const QString part = target + ".part.mp4";
    if (wasCancelling) {
        QFile::remove(part);
        if (m_videoSettled)
            ensureVideoProxyForCurrentSlide();
        return;
    }

    const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0 && QFileInfo(part).size() > 0;
    if (ok) {
        QFile::remove(target);
        QFile::rename(part, target);
    } else {
        QFile::remove(part);
        m_proxyFailed.insert(finishedVideo);
    }
    emit currentChanged();
    if (m_videoSettled)
        ensureVideoProxyForCurrentSlide();
}

QUrl Backend::previewUrlForBackdrop(const BackdropEntry &backdrop) const {
    // Companion loop/intro videos already have a still image at backdrop.path;
    // only standalone video files need an extracted ffmpeg poster frame.
    if (!backdrop.isVideo || backdrop.loopPath != backdrop.path)
        return QUrl::fromLocalFile(backdrop.path);
    const QString cached = videoThumbnailPath(backdrop.path);
    if (QFileInfo::exists(cached))
        return QUrl::fromLocalFile(cached);
    return {};
}

void Backend::ensureVideoThumbnailsForCurrentTheme() {
    const int tIdx = currentThemeIndex();
    if (tIdx < 0 || m_config.ffmpegCmd.isEmpty())
        return;
    const ThemeEntry &theme = m_themes[tIdx];
    const int curB = currentBackdropIndex();
    auto needsPoster = [](const BackdropEntry &b) { return b.isVideo && b.loopPath == b.path; };
    if (curB >= 0 && needsPoster(theme.backdrops[curB]))
        queueVideoThumbnail(theme.backdrops[curB].path, true);
    for (int i = 0; i < theme.backdrops.size(); ++i) {
        if (i != curB && needsPoster(theme.backdrops[i]))
            queueVideoThumbnail(theme.backdrops[i].path, false);
    }
}

void Backend::queueVideoThumbnail(const QString &videoPath, bool front) {
    if (m_config.ffmpegCmd.isEmpty() || m_thumbPending.contains(videoPath) || m_thumbFailed.contains(videoPath))
        return;
    const QString target = videoThumbnailPath(videoPath);
    if (QFileInfo::exists(target))
        return;

    m_thumbPending.insert(videoPath);
    const ThumbJob job{videoPath, target, false};
    if (front)
        m_thumbQueue.prepend(job);
    else
        m_thumbQueue.enqueue(job);
    startNextThumbJob();
}

void Backend::startNextThumbJob() {
    if (m_thumbRunning || m_thumbQueue.isEmpty())
        return;
    QDir().mkpath(m_config.thumbnailCacheDir);
    m_activeThumbJob = m_thumbQueue.dequeue();
    m_thumbRunning = true;

    const QString seek = m_activeThumbJob.retryAtZero ? QStringLiteral("0") : QStringLiteral("1");
    const QString part = m_activeThumbJob.targetPath + ".part.jpg";
    QFile::remove(part);
    m_thumbProcess.start(m_config.ffmpegCmd,
                         {"-v", "error", "-y", "-ss", seek, "-i", m_activeThumbJob.videoPath, "-frames:v", "1", "-vf",
                          "scale=1280:-2", "-q:v", "3", part});
}

void Backend::finishThumbJob(int exitCode, QProcess::ExitStatus exitStatus) {
    m_thumbRunning = false;
    const QString part = m_activeThumbJob.targetPath + ".part.jpg";
    const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0 && QFileInfo(part).size() > 0;
    if (ok) {
        QFile::remove(m_activeThumbJob.targetPath);
        QFile::rename(part, m_activeThumbJob.targetPath);
        m_thumbPending.remove(m_activeThumbJob.videoPath);
        emit currentChanged();
        emit filmstripChanged();
        emit themesChanged();
    } else {
        QFile::remove(part);
        if (!m_activeThumbJob.retryAtZero) {
            m_activeThumbJob.retryAtZero = true;
            m_thumbQueue.prepend(m_activeThumbJob);
        } else {
            m_thumbPending.remove(m_activeThumbJob.videoPath);
            m_thumbFailed.insert(m_activeThumbJob.videoPath);
        }
    }
    startNextThumbJob();
}
