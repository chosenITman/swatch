#pragma once

#include <QColor>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <memory>

#include "backdropscheduler.h"
#include "themeapplier.h"

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool hasSlides READ hasSlides NOTIFY slidesChanged)
    Q_PROPERTY(int slideCount READ slideCount NOTIFY slidesChanged)
    Q_PROPERTY(int currentSlideIndex READ currentSlideIndex NOTIFY currentChanged)
    Q_PROPERTY(int themeCount READ themeCount NOTIFY slidesChanged)
    Q_PROPERTY(int currentThemeIndex READ currentThemeIndex NOTIFY currentChanged)
    Q_PROPERTY(QString currentThemeSlug READ currentThemeSlug NOTIFY currentChanged)
    Q_PROPERTY(QString currentThemeName READ currentThemeName NOTIFY currentChanged)
    Q_PROPERTY(bool currentThemeIsCustom READ currentThemeIsCustom NOTIFY currentChanged)
    Q_PROPERTY(bool currentThemeIsLight READ currentThemeIsLight NOTIFY currentChanged)
    Q_PROPERTY(QString previousThemeName READ previousThemeName NOTIFY currentChanged)
    Q_PROPERTY(QString nextThemeName READ nextThemeName NOTIFY currentChanged)
    Q_PROPERTY(int backdropCount READ backdropCount NOTIFY currentChanged)
    Q_PROPERTY(int currentBackdropIndex READ currentBackdropIndex NOTIFY currentChanged)
    Q_PROPERTY(QString currentBackdropName READ currentBackdropName NOTIFY currentChanged)
    Q_PROPERTY(QUrl currentBackdropUrl READ currentBackdropUrl NOTIFY currentChanged)
    Q_PROPERTY(QUrl currentBackdropVideoUrl READ currentBackdropVideoUrl NOTIFY currentChanged)
    Q_PROPERTY(bool currentBackdropIsVideo READ currentBackdropIsVideo NOTIFY currentChanged)
    Q_PROPERTY(int currentBackdropVideoMaxLoops READ currentBackdropVideoMaxLoops NOTIFY currentChanged)
    Q_PROPERTY(bool videoPlaybackEnabled READ videoPlaybackEnabled CONSTANT)
    Q_PROPERTY(bool videoPreparing READ videoPreparing NOTIFY currentChanged)
    Q_PROPERTY(QColor previewBackground READ previewBackground NOTIFY currentChanged)
    Q_PROPERTY(QColor previewForeground READ previewForeground NOTIFY currentChanged)
    Q_PROPERTY(QColor previewAccent READ previewAccent NOTIFY currentChanged)
    Q_PROPERTY(QColor previewAccentForeground READ previewAccentForeground NOTIFY currentChanged)
    Q_PROPERTY(QColor previewSelection READ previewSelection NOTIFY currentChanged)
    Q_PROPERTY(QVariantList previewSwatches READ previewSwatches NOTIFY currentChanged)
    Q_PROPERTY(QVariantList currentThemeBackdrops READ currentThemeBackdrops NOTIFY filmstripChanged)
    Q_PROPERTY(QVariantList themes READ themes NOTIFY themesChanged)
    Q_PROPERTY(bool livePreview READ livePreview WRITE setLivePreview NOTIFY livePreviewChanged)
    Q_PROPERTY(int rotationIntervalMinutes READ rotationIntervalMinutes WRITE setRotationIntervalMinutes NOTIFY scheduleChanged)
    Q_PROPERTY(bool isCustomRotationInterval READ isCustomRotationInterval NOTIFY scheduleChanged)
    Q_PROPERTY(bool rotateOnNextBoot READ rotateOnNextBoot WRITE setRotateOnNextBoot NOTIFY scheduleChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool hasChanges READ hasChanges NOTIFY appliedStateChanged)
    Q_PROPERTY(bool onInitialSlide READ onInitialSlide NOTIFY currentChanged)
    Q_PROPERTY(QString errorKind READ errorKind NOTIFY errorChanged)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY errorChanged)

public:
    struct Config {
        QString userThemesDir;
        QString stockThemesDir;
        QString userBackgroundsDir;
        QString currentStateDir;
        QString thumbnailCacheDir;
        QString themeAvailableCmd;
        QString ffmpegCmd;
        int liveDebounceMs = 250;
        int backdropDebounceMs = 60;
        int videoStartDebounceMs = 200;
        bool livePreviewDefault = true;
        bool forceVideoPlayback = false;
    };

    static Config defaultConfig();
    static QString formatThemeName(const QString &slug);
    static QString formatBackdropName(const QString &fileName);
    static bool isVideoFile(const QString &fileName);
    static bool isMediaFile(const QString &fileName);

    explicit Backend(QObject *parent = nullptr);
    Backend(const Config &config, std::unique_ptr<ThemeApplier> applier,
            std::unique_ptr<BackdropScheduler> scheduler = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    bool hasSlides() const { return !m_slides.isEmpty(); }
    int slideCount() const { return m_slides.size(); }
    int currentSlideIndex() const { return m_currentSlideIndex; }
    int themeCount() const { return m_themes.size(); }
    int currentThemeIndex() const;
    QString currentThemeSlug() const;
    QString currentThemeName() const;
    bool currentThemeIsCustom() const;
    bool currentThemeIsLight() const;
    QString previousThemeName() const;
    QString nextThemeName() const;
    int backdropCount() const;
    int currentBackdropIndex() const;
    QString currentBackdropName() const;
    QUrl currentBackdropUrl() const;
    QUrl currentBackdropVideoUrl() const;
    bool currentBackdropIsVideo() const;
    int currentBackdropVideoMaxLoops() const;
    bool videoPlaybackEnabled() const;
    bool videoPreparing() const;

    QColor previewBackground() const;
    QColor previewForeground() const;
    QColor previewAccent() const;
    QColor previewAccentForeground() const;
    QColor previewSelection() const;
    QVariantList previewSwatches() const;
    QVariantList currentThemeBackdrops() const;
    QVariantList themes() const;

    bool livePreview() const { return m_livePreview; }
    void setLivePreview(bool enabled);
    int rotationIntervalMinutes() const { return m_schedule.intervalMinutes; }
    bool isCustomRotationInterval() const;
    bool rotateOnNextBoot() const { return m_schedule.rotateOnNextBoot; }
    bool busy() const;
    bool hasChanges() const;
    bool onInitialSlide() const { return hasSlides() && m_currentSlideIndex == m_initialSlideIndex; }
    QString errorKind() const { return m_errorKind; }
    QString errorDetail() const { return m_errorDetail; }

    Q_INVOKABLE void markCurrentVideoCompleted(const QUrl &source);
    Q_INVOKABLE void markCurrentVideoPlaybackFailed(const QUrl &source);
    Q_INVOKABLE void nextSlide();
    Q_INVOKABLE void previousSlide();
    Q_INVOKABLE void nextTheme();
    Q_INVOKABLE void previousTheme();
    Q_INVOKABLE void selectSlide(int index);
    Q_INVOKABLE void selectTheme(int themeIndex);
    Q_INVOKABLE void ensureThemeGridThumbnails();
    Q_INVOKABLE void goToInitial();
    Q_INVOKABLE void toggleLivePreview();
    Q_INVOKABLE void setRotationIntervalMinutes(int minutes);
    Q_INVOKABLE void setRotateOnNextBoot(bool enabled);
    Q_INVOKABLE void toggleRotateOnNextBoot();
    Q_INVOKABLE void keepAndExit();
    Q_INVOKABLE void cancelAndExit();
    Q_INVOKABLE void cancelOnWindowClose();
    Q_INVOKABLE void reload();

signals:
    void slidesChanged();
    void currentChanged();
    void filmstripChanged();
    void themesChanged();
    void livePreviewChanged();
    void scheduleChanged();
    void busyChanged();
    void appliedStateChanged();
    void errorChanged();
    void exitRequested();

private:
    struct BackdropEntry {
        QString path;
        QString introPath;
        QString loopPath;
        QString displayName;
        bool isVideo = false;
        bool fromUserBgDir = false;
    };

    struct ThemeEntry {
        QString slug;
        QString displayName;
        bool isCustom = false;
        bool isLight = false;
        QColor background;
        QColor foreground;
        QColor accent;
        QColor accentForeground;
        QColor selection;
        QVariantList swatches;
        QList<BackdropEntry> backdrops;
        int firstSlideIndex = 0;
    };

    struct Slide {
        int themeIndex = 0;
        int backdropIndex = -1;
    };

    struct ThumbJob {
        QString videoPath;
        QString targetPath;
        bool retryAtZero = false;
    };

    void discoverThemes();
    bool isHardwareThemeAvailable(const QString &slug) const;
    void setCurrentSlideInternal(int index, bool scheduleApply);
    void scheduleLiveApply();
    void applyCurrent(bool keepAliveOnExit);
    void revertToInitial(bool keepAliveOnExit);
    void clearError();
    void finishCurrentVideo(const QUrl &source, bool failed);

    void scheduleVideoStart();
    QString activeVideoPathForCurrentSlide() const;
    QString nextProxyNeededForCurrentSlide() const;
    QUrl previewUrlForBackdrop(const BackdropEntry &backdrop) const;
    QString videoThumbnailPath(const QString &videoPath) const;
    QString videoProxyPath(const QString &videoPath) const;
    void ensureVideoThumbnailsForCurrentTheme();
    void ensureVideoProxyForCurrentSlide();
    void queueVideoThumbnail(const QString &videoPath, bool front);
    void startNextThumbJob();
    void finishThumbJob(int exitCode, QProcess::ExitStatus exitStatus);
    void finishProxyJob(int exitCode, QProcess::ExitStatus exitStatus);

    Config m_config;
    std::unique_ptr<ThemeApplier> m_applier;
    std::unique_ptr<BackdropScheduler> m_scheduler;

    QList<ThemeEntry> m_themes;
    QList<Slide> m_slides;
    int m_currentSlideIndex = -1;

    QString m_initialThemeSlug;
    QString m_initialBackgroundPath;
    bool m_initialBackgroundFromUserDir = false;
    int m_initialSlideIndex = 0;
    bool m_initialRecorded = false;

    bool m_livePreview = true;
    ScheduleState m_initialSchedule;
    ScheduleState m_schedule;
    bool m_exiting = false;
    bool m_liveAppliedAtLeastOnce = false;
    bool m_currentVideoCompleted = false;
    bool m_currentVideoFailed = false;
    bool m_currentIntroFinished = false;
    bool m_videoSettled = false;
    QTimer m_applyDebounce;
    QTimer m_videoStartDebounce;

    QString m_errorKind;
    QString m_errorDetail;

    QProcess m_thumbProcess;
    QQueue<ThumbJob> m_thumbQueue;
    QSet<QString> m_thumbPending;
    QSet<QString> m_thumbFailed;
    ThumbJob m_activeThumbJob;
    bool m_thumbRunning = false;

    QProcess m_proxyProcess;
    QSet<QString> m_proxyFailed;
    mutable QHash<QString, QString> m_thumbPathCache;
    mutable QHash<QString, QString> m_proxyPathCache;
    QString m_activeProxyVideo;
    QString m_activeProxyTarget;
    bool m_proxyRunning = false;
    bool m_proxyCancelling = false;
};
