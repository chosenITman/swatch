#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "backdropscheduler.h"
#include "backend.h"
#include "theme.h"
#include "themeapplier.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool writePng(const QString &path, const QColor &color) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QImage img(64, 40, QImage::Format_RGB32);
    img.fill(color);
    return img.save(path, "PNG");
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QString readText(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeApplier : public ThemeApplier {
public:
    QList<ApplyRequest> calls;

    void setInitialState(const QString &themeSlug, const QString &backgroundPath) override {
        m_theme = themeSlug;
        m_bg = backgroundPath;
    }

    void apply(const ApplyRequest &request) override {
        calls.append(request);
        m_theme = request.themeSlug;
        m_bg = request.backgroundPath;
        emit applied(m_theme, m_bg);
    }

    bool isBusy() const override { return false; }
    QString appliedThemeSlug() const override { return m_theme; }
    QString appliedBackgroundPath() const override { return m_bg; }

private:
    QString m_theme;
    QString m_bg;
};

class FakeScheduler : public BackdropScheduler {
public:
    struct Call {
        ScheduleState state;
        bool keepAliveOnExit = false;
    };

    explicit FakeScheduler(ScheduleState initial = {}) : m_state(initial) {}

    QList<Call> calls;

    ScheduleState readInitialState() override { return m_state; }

    void apply(const ScheduleState &state, bool keepAliveOnExit) override {
        ScheduleState normalized = state;
        normalized.intervalMinutes = normalizeIntervalMinutes(state.intervalMinutes);
        calls.append(Call{normalized, keepAliveOnExit});
        m_state = normalized;
        emit applied(m_state);
    }

    bool isBusy() const override { return false; }
    ScheduleState appliedState() const override { return m_state; }

private:
    ScheduleState m_state;
};

Backend::Config makeSampleFixture(QTemporaryDir &dir) {
    Backend::Config cfg;
    cfg.userThemesDir = dir.filePath("user-themes");
    cfg.stockThemesDir = dir.filePath("stock-themes");
    cfg.userBackgroundsDir = dir.filePath("user-bgs");
    cfg.currentStateDir = dir.filePath("current");
    cfg.thumbnailCacheDir = dir.filePath("thumbs");
    cfg.liveDebounceMs = 0;
    cfg.backdropDebounceMs = 0;
    cfg.videoStartDebounceMs = 0;

    // Stock theme: alpha (2 backdrops)
    write(cfg.stockThemesDir + "/alpha/colors.toml",
          "background = \"#101218\"\nforeground = \"#e0e4ec\"\naccent = \"#7aa2f7\"\n");
    writePng(cfg.stockThemesDir + "/alpha/backgrounds/01-dawn.png", QColor("#304060"));
    writePng(cfg.stockThemesDir + "/alpha/backgrounds/02-dusk.png", QColor("#603050"));

    // Stock theme: beta with user overlay overriding colors and adding a backdrop
    write(cfg.stockThemesDir + "/beta-night/colors.toml",
          "background = \"#111111\"\nforeground = \"#eeeeee\"\naccent = \"#ff0000\"\n");
    write(cfg.userThemesDir + "/beta-night/colors.toml",
          "background = \"#181926\"\nforeground = \"#cad3f5\"\naccent = \"#a6da95\"\n");
    writePng(cfg.stockThemesDir + "/beta-night/backgrounds/01-forest.png", QColor("#205030"));
    writePng(cfg.userBackgroundsDir + "/beta-night/00-custom-sky.png", QColor("#206080"));

    // User-only theme with no backdrops (color palette only)
    write(cfg.userThemesDir + "/minimal-slate/colors.toml",
          "mode = \"light\"\nbackground = \"#f4f5f7\"\nforeground = \"#1e2026\"\naccent = \"#3b82f6\"\n");

    // Current state: beta-night on 01-forest.png
    write(cfg.currentStateDir + "/theme.name", "beta-night\n");
    writePng(cfg.currentStateDir + "/theme/backgrounds/01-forest.png", QColor("#205030"));
    QFile::link(cfg.currentStateDir + "/theme/backgrounds/01-forest.png", cfg.currentStateDir + "/background");
    return cfg;
}

} // namespace

class SwatchTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void discoversThemesOverlaysAndStartsOnCurrent() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        auto applier = std::make_unique<FakeApplier>();
        Backend backend(cfg, std::move(applier));

        QVERIFY(backend.hasSlides());
        QCOMPARE(backend.themeCount(), 3);
        // alpha (2) + beta-night (2) + minimal-slate (1) = 5 slides
        QCOMPARE(backend.slideCount(), 5);

        // Starts on beta-night's 01-forest.png (index 3: 0,1=alpha; 2=00-custom-sky; 3=01-forest).
        QCOMPARE(backend.currentThemeSlug(), QString("beta-night"));
        QCOMPARE(backend.currentThemeName(), QString("Beta Night"));
        QVERIFY(backend.currentThemeIsCustom());
        // Overlay colors.toml won over stock colors.toml.
        QCOMPARE(backend.previewAccent(), QColor("#a6da95"));
        QCOMPARE(backend.backdropCount(), 2);
        QCOMPARE(backend.currentBackdropIndex(), 1);
        QCOMPARE(backend.currentBackdropName(), QString("01 Forest"));
        QVERIFY(backend.onInitialSlide());
    }

    void scrollsContinuouslyAcrossBackdropsAndThemesWithWrap() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        auto applier = std::make_unique<FakeApplier>();
        Backend backend(cfg, std::move(applier));

        // Start: beta-night / 01 Forest (slide 3)
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("minimal-slate"));
        QCOMPARE(backend.backdropCount(), 0);
        QVERIFY(backend.currentThemeIsLight());

        // Wrap around to alpha / 01 Dawn
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QCOMPARE(backend.currentBackdropIndex(), 0);
        QCOMPARE(backend.currentBackdropName(), QString("01 Dawn"));

        // Move through alpha's second backdrop
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QCOMPARE(backend.currentBackdropIndex(), 1);
        QCOMPARE(backend.currentBackdropName(), QString("02 Dusk"));

        // Into beta-night's first backdrop (user extra background)
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("beta-night"));
        QCOMPARE(backend.currentBackdropIndex(), 0);
        QCOMPARE(backend.currentBackdropName(), QString("00 Custom Sky"));

        // Going backwards crosses back into alpha's last backdrop
        backend.previousSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QCOMPARE(backend.currentBackdropIndex(), 1);

        // Jumping themes skips remaining backdrops
        backend.nextTheme();
        QCOMPARE(backend.currentThemeSlug(), QString("beta-night"));
        QCOMPARE(backend.currentBackdropIndex(), 0);
        backend.previousTheme();
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QCOMPARE(backend.currentBackdropIndex(), 0);
    }

    void livePreviewKeepAndCancelBehaviors() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        auto applierOwned = std::make_unique<FakeApplier>();
        FakeApplier *applier = applierOwned.get();
        Backend backend(cfg, std::move(applierOwned));

        QCOMPARE(applier->calls.size(), 0);
        QVERIFY(!backend.hasChanges());

        // Moving with live preview ON applies immediately (debounce is 0 in fixture).
        backend.nextSlide();
        QCOMPARE(applier->calls.size(), 1);
        QCOMPARE(applier->calls.last().themeSlug, QString("minimal-slate"));
        QVERIFY(backend.hasChanges());

        // Cancel reverts back to initial theme + backdrop and emits exitRequested.
        QSignalSpy exitSpy(&backend, &Backend::exitRequested);
        backend.cancelAndExit();
        QCOMPARE(exitSpy.count(), 1);
        QCOMPARE(applier->calls.size(), 2);
        QCOMPARE(applier->calls.last().themeSlug, QString("beta-night"));
        QVERIFY(applier->calls.last().backgroundPath.endsWith("01-forest.png"));
        QVERIFY(applier->calls.last().keepAliveOnExit);
    }

    void previewOnlyAppliesOnKeepAndNoopsOnCancel() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        cfg.livePreviewDefault = false;
        auto applierOwned = std::make_unique<FakeApplier>();
        FakeApplier *applier = applierOwned.get();
        Backend backend(cfg, std::move(applierOwned));

        backend.nextSlide();
        backend.nextSlide();
        QCOMPARE(applier->calls.size(), 0);
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));

        QSignalSpy exitSpy(&backend, &Backend::exitRequested);
        backend.keepAndExit();
        QCOMPARE(exitSpy.count(), 1);
        QCOMPARE(applier->calls.size(), 1);
        QCOMPARE(applier->calls.last().themeSlug, QString("alpha"));
        QVERIFY(applier->calls.last().backgroundPath.endsWith("01-dawn.png"));
        QVERIFY(applier->calls.last().keepAliveOnExit);
    }

    void hardwareThemeIsSkippedWhenUnavailable() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        write(cfg.stockThemesDir + "/hw-only/colors.toml", "background = \"#000000\"\n");
        write(cfg.stockThemesDir + "/hw-only/hardware", "special\n");
        const QString fakeAvail = dir.filePath("fake-avail");
        write(fakeAvail, "#!/bin/bash\nexit 1\n");
        QFile::setPermissions(fakeAvail, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        cfg.themeAvailableCmd = fakeAvail;

        Backend backend(cfg, std::make_unique<FakeApplier>());
        QCOMPARE(backend.themeCount(), 3);
    }

    void videoBackdropExposesVideoUrlAndStillDoesNot() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        const QString videoPath = cfg.userThemesDir + "/beta-night/backgrounds/02-motion.mp4";
        write(videoPath, "not-a-real-mp4");
        cfg.ffmpegCmd.clear();

        Backend backend(cfg, std::make_unique<FakeApplier>());
        // Starts on 01-forest.png (still image).
        QVERIFY(!backend.currentBackdropIsVideo());
        QVERIFY(backend.currentBackdropVideoUrl().isEmpty());

        // Next slide in beta-night is 02-motion.mp4.
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("beta-night"));
        QVERIFY(backend.currentBackdropIsVideo());
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(videoPath));
    }

    void companionLoopVideoResolvesForStillBackdrop() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        const QString loopPath = cfg.stockThemesDir + "/beta-night/backgrounds/loops/01-forest.mp4";
        write(loopPath, "fake-loop");
        cfg.ffmpegCmd.clear();

        auto applierOwned = std::make_unique<FakeApplier>();
        FakeApplier *applier = applierOwned.get();
        Backend backend(cfg, std::move(applierOwned));

        // Starts on beta-night's 01-forest.png, which has a companion loop video.
        QVERIFY(backend.currentBackdropIsVideo());
        QCOMPARE(backend.currentBackdropVideoMaxLoops(), 4);
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(loopPath));
        QCOMPARE(backend.currentBackdropUrl(),
                 QUrl::fromLocalFile(cfg.stockThemesDir + "/beta-night/backgrounds/01-forest.png"));

        // Keeping still hands Omarchy the still wallpaper path, not the loop file.
        backend.keepAndExit();
        QCOMPARE(applier->calls.size(), 1);
        QVERIFY(applier->calls.last().backgroundPath.endsWith("/backgrounds/01-forest.png"));
    }

    void companionIntroVideoChainsIntoLoop() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        const QString introPath = cfg.stockThemesDir + "/alpha/backgrounds/intros/01-dawn.mp4";
        write(introPath, "fake-intro");
        // When both intro and loop exist, play intro once, then chain into the 4-loop video.
        const QString loopPath = cfg.stockThemesDir + "/beta-night/backgrounds/loops/01-forest.mp4";
        const QString betaIntroPath = cfg.stockThemesDir + "/beta-night/backgrounds/intros/01-forest.mp4";
        write(loopPath, "fake-loop");
        write(betaIntroPath, "fake-beta-intro");
        cfg.ffmpegCmd.clear();
        cfg.forceVideoPlayback = true;

        Backend backend(cfg, std::make_unique<FakeApplier>());
        QCOMPARE(backend.currentThemeSlug(), QString("beta-night"));
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(betaIntroPath));
        QCOMPARE(backend.currentBackdropVideoMaxLoops(), 1);

        // Completing the intro hands off cleanly to the companion loop video.
        backend.markCurrentVideoCompleted(QUrl::fromLocalFile(betaIntroPath));
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(loopPath));
        QCOMPARE(backend.currentBackdropVideoMaxLoops(), 4);

        // Intro-only backdrop plays once and stays on its intro video with maxLoops == 1.
        backend.selectSlide(0); // alpha / 01-dawn
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QVERIFY(backend.currentBackdropIsVideo());
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(introPath));
        QCOMPARE(backend.currentBackdropVideoMaxLoops(), 1);
        backend.markCurrentVideoCompleted(QUrl::fromLocalFile(introPath));
        QCOMPARE(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(introPath));
    }

    void backdropVideoComponentPlaysRealClip() {
        QTemporaryDir dir;
        const QString clip = dir.filePath("clip.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=c=blue:s=160x90:d=1",
                                "-c:v", "libx264", "-pix_fmt", "yuv420p", clip});
        QVERIFY2(ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0,
                 qPrintable(QString::fromUtf8(ffmpeg.readAllStandardError())));

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        QQmlComponent component(&engine, QUrl("qrc:/BackdropVideo.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));

        obj->setProperty("source", QUrl::fromLocalFile(clip));
        obj->setProperty("playing", true);
        QTRY_VERIFY_WITH_TIMEOUT(obj->property("ready").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(obj->property("position").toInt() > 0, 5000);

        obj->setProperty("playing", false);
        QTRY_VERIFY(!obj->property("ready").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void videoProxyTranscodesAndPlaysSmoothly() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        cfg.ffmpegCmd = QStandardPaths::findExecutable("ffmpeg");
        cfg.forceVideoPlayback = true;
        QVERIFY(!cfg.ffmpegCmd.isEmpty());

        const QString loopPath = cfg.stockThemesDir + "/beta-night/backgrounds/loops/01-forest.mp4";
        QDir().mkpath(QFileInfo(loopPath).absolutePath());
        QProcess ffmpeg;
        ffmpeg.start(cfg.ffmpegCmd, {"-v", "error", "-y", "-f", "lavfi", "-i", "color=c=green:s=1920x1080:d=0.4",
                                     "-c:v", "libx264", "-pix_fmt", "yuv420p", loopPath});
        QVERIFY2(ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0,
                 qPrintable(QString::fromUtf8(ffmpeg.readAllStandardError())));

        Backend backend(cfg, std::make_unique<FakeApplier>());
        QVERIFY(backend.currentBackdropIsVideo());
        // Proxy transcodes asynchronously and emits currentChanged once ready.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.currentBackdropVideoUrl().isEmpty(), 10000);
        const QString proxyFile = backend.currentBackdropVideoUrl().toLocalFile();
        QVERIFY(proxyFile.startsWith(cfg.thumbnailCacheDir + "/proxies/"));
        QVERIFY(QFileInfo(proxyFile).size() > 0);

        // Verify the cached proxy plays and keeps looping past its 0.4s duration.
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl("qrc:/BackdropVideo.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY(obj);
        obj->setProperty("source", backend.currentBackdropVideoUrl());
        obj->setProperty("playing", true);
        QTRY_VERIFY_WITH_TIMEOUT(obj->property("ready").toBool(), 5000);
        QTest::qWait(650);
        QVERIFY(obj->property("ready").toBool());
        obj->setProperty("playing", false);
    }

    void videoNeverLocksNavigationAndDebouncesStart() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        const QString loopPath = cfg.stockThemesDir + "/beta-night/backgrounds/loops/01-forest.mp4";
        write(loopPath, "fake-loop");
        cfg.ffmpegCmd.clear();
        cfg.forceVideoPlayback = true;
        cfg.videoStartDebounceMs = 120;

        Backend backend(cfg, std::make_unique<FakeApplier>());
        const int videoSlide = backend.currentSlideIndex();
        QVERIFY(backend.currentBackdropIsVideo());
        // Video waits for the settle debounce before starting so rapid flips
        // never spin up playback or proxy encodes on skipped themes.
        QVERIFY(backend.currentBackdropVideoUrl().isEmpty());

        // Navigation works immediately before the video even starts.
        backend.nextSlide();
        QCOMPARE(backend.currentThemeSlug(), QString("minimal-slate"));
        backend.previousSlide();
        QCOMPARE(backend.currentSlideIndex(), videoSlide);
        QVERIFY(backend.currentBackdropVideoUrl().isEmpty());

        // Pausing past the debounce starts video playback.
        QTRY_COMPARE_WITH_TIMEOUT(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(loopPath), 1000);

        // Navigation still works immediately mid-playback and stops the active video URL.
        backend.nextTheme();
        QCOMPARE(backend.currentThemeSlug(), QString("minimal-slate"));
        QVERIFY(backend.currentBackdropVideoUrl().isEmpty());

        backend.selectSlide(videoSlide);
        QCOMPARE(backend.currentSlideIndex(), videoSlide);
        QVERIFY(backend.currentBackdropVideoUrl().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.currentBackdropVideoUrl(), QUrl::fromLocalFile(loopPath), 1000);
    }

    void backdropVideoEmitsFirstPassCompletedAndKeepsLooping() {
        QTemporaryDir dir;
        const QString clip = dir.filePath("short-loop.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=c=red:s=160x90:d=0.5",
                                "-c:v", "libx264", "-pix_fmt", "yuv420p", clip});
        QVERIFY2(ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0,
                 qPrintable(QString::fromUtf8(ffmpeg.readAllStandardError())));

        QQmlEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        QQmlComponent component(&engine, QUrl("qrc:/BackdropVideo.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));

        QSignalSpy passSpy(obj.get(), SIGNAL(firstPassCompleted(QUrl)));
        QVERIFY(passSpy.isValid());

        const QUrl clipUrl = QUrl::fromLocalFile(clip);
        obj->setProperty("source", clipUrl);
        obj->setProperty("playing", true);
        QVERIFY(!obj->property("completedFirstPass").toBool());

        // Wait for the 0.5s video to complete at least one full playthrough.
        QTRY_COMPARE_WITH_TIMEOUT(passSpy.count(), 1, 5000);
        QVERIFY(obj->property("completedFirstPass").toBool());
        QCOMPARE(passSpy.at(0).at(0).toUrl(), clipUrl);

        // Video stays playing on subsequent loops without re-emitting firstPassCompleted,
        // then stops automatically once maxLoops (4) finishes.
        QCOMPARE(obj->property("maxLoops").toInt(), 4);
        QVERIFY(!obj->property("finishedAllLoops").toBool());
        QTest::qWait(350);
        QVERIFY(obj->property("ready").toBool());
        QCOMPARE(passSpy.count(), 1);

        QTRY_VERIFY_WITH_TIMEOUT(obj->property("finishedAllLoops").toBool(), 5000);
        QCOMPARE(obj->property("completedLoops").toInt(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(!obj->property("ready").toBool(), 2000);
        QCOMPARE(passSpy.count(), 1);

        obj->setProperty("playing", false);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void backdropVideoSinglePassIntroStopsAfterOnePass() {
        QTemporaryDir dir;
        const QString clip = dir.filePath("intro.mp4");
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "color=c=purple:s=160x90:d=0.4",
                                "-c:v", "libx264", "-pix_fmt", "yuv420p", clip});
        QVERIFY2(ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0,
                 qPrintable(QString::fromUtf8(ffmpeg.readAllStandardError())));

        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl("qrc:/BackdropVideo.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));

        QSignalSpy passSpy(obj.get(), SIGNAL(firstPassCompleted(QUrl)));
        const QUrl clipUrl = QUrl::fromLocalFile(clip);
        obj->setProperty("maxLoops", 1);
        obj->setProperty("source", clipUrl);
        obj->setProperty("playing", true);

        QTRY_COMPARE_WITH_TIMEOUT(passSpy.count(), 1, 5000);
        QVERIFY(obj->property("finishedAllLoops").toBool());
        QCOMPARE(obj->property("completedLoops").toInt(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!obj->property("ready").toBool(), 2000);
        obj->setProperty("playing", false);
    }

    void backdropVideoHandsOffFromIntroToFourPassLoop() {
        QTemporaryDir dir;
        const QString introClip = dir.filePath("intro.mp4");
        const QString loopClip = dir.filePath("loop.mp4");
        auto makeClip = [&](const QString &path, const QString &color, const QString &duration) {
            QProcess ffmpeg;
            ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi",
                                    "-i", QString("color=c=%1:s=160x90:d=%2").arg(color, duration),
                                    "-c:v", "libx264", "-pix_fmt", "yuv420p", path});
            return ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0;
        };
        QVERIFY(makeClip(introClip, "purple", "0.4"));
        QVERIFY(makeClip(loopClip, "green", "0.4"));

        // Mirror Main.qml: swap maxLoops and source synchronously inside the
        // firstPassCompleted handler so any MediaPlayer EndOfMedia re-entrancy bug fails.
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            Item {
                property url introUrl
                property url loopUrl
                property bool introDone: false
                property int passCount: 0
                property url lastPassedUrl
                readonly property alias video: bv

                BackdropVideo {
                    id: bv
                    maxLoops: parent.introDone ? 4 : 1
                    source: parent.introDone ? parent.loopUrl : parent.introUrl
                    playing: true
                    onFirstPassCompleted: function(finishedSource) {
                        parent.passCount += 1
                        parent.lastPassedUrl = finishedSource
                        if (!parent.introDone)
                            parent.introDone = true
                    }
                }
            }
        )", QUrl("qrc:/IntroLoopHandoffTest.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));

        const QUrl introUrl = QUrl::fromLocalFile(introClip);
        const QUrl loopUrl = QUrl::fromLocalFile(loopClip);
        std::unique_ptr<QObject> host(component.createWithInitialProperties({
            {"introUrl", introUrl},
            {"loopUrl", loopUrl},
        }));
        QVERIFY2(host != nullptr, qPrintable(component.errorString()));
        auto *video = host->property("video").value<QObject *>();
        QVERIFY(video != nullptr);

        // Intro completes once and hands off cleanly to the 4-pass loop clip.
        QTRY_VERIFY_WITH_TIMEOUT(host->property("introDone").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(host->property("passCount").toInt(), 2, 5000);
        QCOMPARE(host->property("lastPassedUrl").toUrl(), loopUrl);
        QTRY_VERIFY_WITH_TIMEOUT(video->property("finishedAllLoops").toBool(), 6000);
        QCOMPARE(video->property("completedLoops").toInt(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(!video->property("ready").toBool(), 2000);
        video->setProperty("playing", false);
    }

    void backdropVideoSwitchesCleanlyMidLoop() {
        QTemporaryDir dir;
        const QString loopClip = dir.filePath("loop.mp4");
        const QString nextIntro = dir.filePath("next-intro.mp4");
        auto makeClip = [&](const QString &path, const QString &color, const QString &duration) {
            QProcess ffmpeg;
            ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi",
                                    "-i", QString("color=c=%1:s=160x90:d=%2").arg(color, duration),
                                    "-c:v", "libx264", "-pix_fmt", "yuv420p", path});
            return ffmpeg.waitForFinished(10000) && ffmpeg.exitCode() == 0;
        };
        QVERIFY(makeClip(loopClip, "blue", "1.5"));
        QVERIFY(makeClip(nextIntro, "orange", "0.5"));

        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl("qrc:/BackdropVideo.qml"));
        QVERIFY2(!component.isError(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> obj(component.create());
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));

        QSignalSpy passSpy(obj.get(), SIGNAL(firstPassCompleted(QUrl)));
        QVERIFY(passSpy.isValid());

        // Start playing a 4-loop clip, then interrupt it mid-playback by switching
        // to another clip with maxLoops = 1 (matching pressing Right during a loop).
        obj->setProperty("maxLoops", 4);
        obj->setProperty("source", QUrl::fromLocalFile(loopClip));
        obj->setProperty("playing", true);
        QTRY_VERIFY_WITH_TIMEOUT(obj->property("ready").toBool(), 5000);
        QTest::qWait(250);

        const QUrl nextUrl = QUrl::fromLocalFile(nextIntro);
        obj->setProperty("maxLoops", 1);
        obj->setProperty("source", nextUrl);

        // The new clip must load, play to completion, and emit firstPassCompleted.
        QTRY_COMPARE_WITH_TIMEOUT(passSpy.count(), 1, 5000);
        QCOMPARE(passSpy.at(0).at(0).toUrl(), nextUrl);
        QVERIFY(obj->property("finishedAllLoops").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!obj->property("ready").toBool(), 2000);
        obj->setProperty("playing", false);
    }

    void omarchyApplierRunsThemeAndBackdropScripts() {
        QTemporaryDir dir;
        const QString stateDir = dir.filePath("state");
        const QString logPath = dir.filePath("applier.log");
        writePng(stateDir + "/theme/backgrounds/01.png", QColor("#112233"));
        writePng(stateDir + "/theme/backgrounds/02.png", QColor("#445566"));

        const QString fakeThemeSet = dir.filePath("theme-set");
        write(fakeThemeSet,
              "#!/bin/bash\n"
              "echo \"theme:$1\" >> '" + logPath.toUtf8() + "'\n"
              "ln -nsf '" + (stateDir + "/theme/backgrounds/01.png").toUtf8() + "' '" + (stateDir + "/background").toUtf8() + "'\n");
        QFile::setPermissions(fakeThemeSet, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        const QString fakeBgSet = dir.filePath("bg-set");
        write(fakeBgSet,
              "#!/bin/bash\n"
              "echo \"bg:$1\" >> '" + logPath.toUtf8() + "'\n"
              "ln -nsf \"$1\" '" + (stateDir + "/background").toUtf8() + "'\n");
        QFile::setPermissions(fakeBgSet, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        OmarchyThemeApplier applier(stateDir, fakeThemeSet, fakeBgSet);
        applier.setInitialState("old-theme", stateDir + "/theme/backgrounds/01.png");

        // Switching to a new theme with a non-default backdrop invokes theme-set then bg-set.
        QSignalSpy appliedSpy(&applier, &ThemeApplier::applied);
        applier.apply(ApplyRequest{"new-theme", "/some/stock/backgrounds/02.png", false, false});
        QTRY_COMPARE(appliedSpy.count(), 1);
        const QStringList firstCalls = readText(logPath).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(firstCalls.size(), 2);
        QCOMPARE(firstCalls[0], QString("theme:new-theme"));
        QVERIFY(firstCalls[1].endsWith("/theme/backgrounds/02.png"));

        // Switching backdrop within the same theme skips theme-set completely.
        applier.apply(ApplyRequest{"new-theme", "/some/stock/backgrounds/01.png", false, false});
        QTRY_COMPARE(appliedSpy.count(), 2);
        const QStringList allCalls = readText(logPath).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(allCalls.size(), 3);
        QVERIFY(allCalls[2].startsWith("bg:"));
        QVERIFY(allCalls[2].endsWith("/theme/backgrounds/01.png"));
    }

    void calendarExpressionsUseWallClockAndRoundTrip() {
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(0), QString());
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(15), QString("*-*-* *:00/15:00"));
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(60), QString("*-*-* 00/1:00:00"));
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(360), QString("*-*-* 00/6:00:00"));
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(720), QString("*-*-* 00/12:00:00"));
        QCOMPARE(BackdropScheduler::calendarExpressionForMinutes(1440), QString("*-*-* 00:00:00"));

        QCOMPARE(BackdropScheduler::parseCalendarExpression("hourly"), 60);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("daily"), 1440);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("*-*-* *:00/15:00"), 15);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("*-*-* 00/1:00:00"), 60);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("*-*-* 00/6:00:00"), 360);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("*-*-* 00/12:00:00"), 720);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("*-*-* 00:00:00"), 1440);
        QCOMPARE(BackdropScheduler::parseCalendarExpression("invalid"), 0);
    }

    void systemdSchedulerManagesClockTimerAndNextBootUnits() {
        QTemporaryDir dir;
        const QString userDir = dir.filePath("systemd-user");
        const QString logPath = dir.filePath("systemctl.log");
        const QString fakeSystemctl = dir.filePath("systemctl");

        write(fakeSystemctl,
              "#!/bin/bash\n"
              "echo \"$*\" >> '" + logPath.toUtf8() + "'\n"
              "userdir='" + userDir.toUtf8() + "'\n"
              "if [[ $2 == enable ]]; then\n"
              "  unit=\"${@: -1}\"\n"
              "  target=$(sed -n 's/^WantedBy=//p' \"$userdir/$unit\" | head -n1)\n"
              "  wants=\"$userdir/${target}.wants\"\n"
              "  mkdir -p \"$wants\"\n"
              "  ln -nsf \"$userdir/$unit\" \"$wants/$unit\"\n"
              "elif [[ $2 == disable ]]; then\n"
              "  unit=\"${@: -1}\"\n"
              "  rm -f \"$userdir/graphical-session.target.wants/$unit\" \"$userdir/graphical-session-pre.target.wants/$unit\"\n"
              "fi\n");
        QFile::setPermissions(fakeSystemctl, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        SystemdBackdropScheduler scheduler(userDir, fakeSystemctl, "/usr/bin/swatch");
        QCOMPARE(scheduler.readInitialState(), (ScheduleState{0, false}));

        // Enable 6h clock schedule.
        QSignalSpy appliedSpy(&scheduler, &BackdropScheduler::applied);
        scheduler.apply(ScheduleState{360, false}, false);
        QTRY_COMPARE(appliedSpy.count(), 1);

        const QString timerText = readText(userDir + "/swatch-rotate.timer");
        QVERIFY(timerText.contains("OnCalendar=*-*-* 00/6:00:00"));
        QVERIFY(timerText.contains("WantedBy=graphical-session.target"));
        QVERIFY(!timerText.contains("OnUnitActiveSec"));
        QVERIFY(!timerText.contains("OnBootSec"));
        QVERIFY(!timerText.contains("Persistent="));

        const QString serviceText = readText(userDir + "/swatch-rotate.service");
        QVERIFY(serviceText.contains("ConditionEnvironment=OMARCHY_PATH"));
        QVERIFY(serviceText.contains("ConditionEnvironment=WAYLAND_DISPLAY"));
        QVERIFY(serviceText.contains("ExecStart=/usr/bin/swatch --rotate-backdrop"));

        // Enable next-boot rotation without --now so it waits until next boot.
        scheduler.apply(ScheduleState{360, true}, false);
        QTRY_COMPARE(appliedSpy.count(), 2);

        const QString bootText = readText(userDir + "/swatch-rotate-boot.service");
        QVERIFY(bootText.contains("Before=graphical-session-pre.target"));
        QVERIFY(bootText.contains("WantedBy=graphical-session-pre.target"));
        QVERIFY(bootText.contains("Environment=PATH=%h/.local/bin:/usr/share/omarchy/bin:/usr/local/bin:/usr/bin"));
        QVERIFY(bootText.contains("ExecStart=/usr/bin/swatch --rotate-backdrop --consume-boot"));
        const QStringList cmds = readText(logPath).split('\n', Qt::SkipEmptyParts);
        QVERIFY(cmds.contains("--user enable swatch-rotate-boot.service"));
        QVERIFY(!cmds.contains("--user enable --now swatch-rotate-boot.service"));

        // Fresh scheduler reads back both active units without running systemctl.
        SystemdBackdropScheduler reader(userDir, fakeSystemctl, "/usr/bin/swatch");
        QCOMPARE(reader.readInitialState(), (ScheduleState{360, true}));

        // Disabling both removes the units and disables them via systemctl.
        scheduler.apply(ScheduleState{0, false}, false);
        QTRY_COMPARE(appliedSpy.count(), 3);
        QVERIFY(!QFileInfo::exists(userDir + "/swatch-rotate.timer"));
        QVERIFY(!QFileInfo::exists(userDir + "/swatch-rotate.service"));
        QVERIFY(!QFileInfo::exists(userDir + "/swatch-rotate-boot.service"));
        QCOMPARE(reader.readInitialState(), (ScheduleState{0, false}));
    }

    void rotateBackdropStaysWithinCurrentThemeAndConsumesBootUnit() {
        QTemporaryDir dir;
        const QString logPath = dir.filePath("bg-next.log");
        const QString fakeBgNext = dir.filePath("omarchy-theme-bg-next");
        write(fakeBgNext, "#!/bin/bash\necho next >> '" + logPath.toUtf8() + "'\n");
        QFile::setPermissions(fakeBgNext, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        const QString fakeSystemctl = dir.filePath("systemctl");
        write(fakeSystemctl, "#!/bin/bash\nexit 0\n");
        QFile::setPermissions(fakeSystemctl, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        BackdropScheduler::RotateConfig cfg;
        cfg.currentStateDir = dir.filePath("current");
        cfg.userBackgroundsDir = dir.filePath("user-bgs");
        cfg.bgNextCmd = fakeBgNext;
        cfg.systemdUserDir = dir.filePath("systemd-user");
        cfg.systemctlCmd = fakeSystemctl;

        write(cfg.currentStateDir + "/theme.name", "solo\n");

        // Zero backdrops: quiet no-op, never invokes omarchy-theme-bg-next.
        QVERIFY(BackdropScheduler::rotateCurrentThemeBackdrop(cfg, false));
        QCOMPARE(lines(logPath), 0);

        // Single backdrop: still quiet no-op.
        writePng(cfg.currentStateDir + "/theme/backgrounds/01.png", QColor("#112233"));
        QVERIFY(BackdropScheduler::rotateCurrentThemeBackdrop(cfg, false));
        QCOMPARE(lines(logPath), 0);

        // Two backdrops in the current theme: invokes omarchy-theme-bg-next once
        // and consumes the one-shot boot unit when requested.
        writePng(cfg.userBackgroundsDir + "/solo/02.png", QColor("#445566"));
        const QString bootUnit = cfg.systemdUserDir + "/swatch-rotate-boot.service";
        const QString bootLink = cfg.systemdUserDir + "/graphical-session-pre.target.wants/swatch-rotate-boot.service";
        write(bootUnit, "[Unit]\nDescription=test\n");
        QDir().mkpath(QFileInfo(bootLink).absolutePath());
        QFile::link(bootUnit, bootLink);

        QVERIFY(BackdropScheduler::rotateCurrentThemeBackdrop(cfg, true));
        QCOMPARE(lines(logPath), 1);
        QVERIFY(!QFileInfo::exists(bootUnit));
        QVERIFY(!QFileInfo(bootLink).isSymLink());
    }

    void scheduleAppliesImmediatelyAndRevertsOnCancel() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        cfg.livePreviewDefault = false;
        auto schedulerOwned = std::make_unique<FakeScheduler>(ScheduleState{60, false});
        FakeScheduler *scheduler = schedulerOwned.get();
        Backend backend(cfg, std::make_unique<FakeApplier>(), std::move(schedulerOwned));

        QCOMPARE(backend.rotationIntervalMinutes(), 60);
        QVERIFY(!backend.isCustomRotationInterval());
        QVERIFY(!backend.rotateOnNextBoot());
        QCOMPARE(scheduler->calls.size(), 0);

        // Selecting a schedule applies immediately even when livePreview is off.
        backend.setRotationIntervalMinutes(180);
        QCOMPARE(backend.rotationIntervalMinutes(), 180);
        QVERIFY(backend.isCustomRotationInterval());
        QCOMPARE(scheduler->calls.size(), 1);
        QCOMPARE(scheduler->calls.last().state, (ScheduleState{180, false}));
        QVERIFY(!scheduler->calls.last().keepAliveOnExit);

        // Toggling next-boot applies immediately too.
        backend.toggleRotateOnNextBoot();
        QVERIFY(backend.rotateOnNextBoot());
        QCOMPARE(scheduler->calls.size(), 2);
        QCOMPARE(scheduler->calls.last().state, (ScheduleState{180, true}));
        QVERIFY(backend.hasChanges());

        // Cancelling reverts both the clock schedule and next-boot toggle.
        backend.cancelAndExit();
        QCOMPARE(backend.rotationIntervalMinutes(), 60);
        QVERIFY(!backend.rotateOnNextBoot());
        QCOMPARE(scheduler->calls.size(), 3);
        QCOMPARE(scheduler->calls.last().state, (ScheduleState{60, false}));
        QVERIFY(scheduler->calls.last().keepAliveOnExit);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void themesGridExposesAllThemesAndSelectThemeJumps() {
        QTemporaryDir dir;
        Backend::Config cfg = makeSampleFixture(dir);
        auto applierOwned = std::make_unique<FakeApplier>();
        Backend backend(cfg, std::move(applierOwned));

        const QVariantList themes = backend.themes();
        QCOMPARE(themes.size(), 3);
        const QVariantMap first = themes[0].toMap();
        QCOMPARE(first.value("slug").toString(), QString("alpha"));
        QCOMPARE(first.value("name").toString(), QString("Alpha"));
        QCOMPARE(first.value("backdropCount").toInt(), 2);
        QVERIFY(first.value("previewUrl").toUrl().isValid());
        QVERIFY(!first.value("previewUrl").toUrl().isEmpty());
        QCOMPARE(first.value("swatches").toList().size(), 6);

        const QVariantMap paletteOnly = themes[2].toMap();
        QCOMPARE(paletteOnly.value("slug").toString(), QString("minimal-slate"));
        QCOMPARE(paletteOnly.value("backdropCount").toInt(), 0);
        QVERIFY(paletteOnly.value("isCustom").toBool());
        QVERIFY(paletteOnly.value("previewUrl").toUrl().isEmpty());

        backend.selectTheme(0);
        QCOMPARE(backend.currentThemeSlug(), QString("alpha"));
        QCOMPARE(backend.currentBackdropIndex(), 0);

        backend.selectTheme(2);
        QCOMPARE(backend.currentThemeSlug(), QString("minimal-slate"));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend::Config cfg = makeSampleFixture(dir);
        auto applierOwned = std::make_unique<FakeApplier>();
        FakeApplier *applier = applierOwned.get();
        auto schedulerOwned = std::make_unique<FakeScheduler>();
        FakeScheduler *scheduler = schedulerOwned.get();
        Backend backend(cfg, std::move(applierOwned), std::move(schedulerOwned));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *title = item(window->contentItem(), "themeTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("Beta Night"));

        // QtMultimedia stays unloaded when no video is playing.
        auto *videoLoader = item(window->contentItem(), "videoLoader");
        QVERIFY(videoLoader);
        QVERIFY(!videoLoader->property("active").toBool());

        // Right arrow advances to minimal-slate, then wraps to alpha.
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(title->property("text").toString(), QString("Minimal Slate"));
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(title->property("text").toString(), QString("Alpha"));

        // Left arrow steps back to minimal-slate.
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(title->property("text").toString(), QString("Minimal Slate"));

        // Up arrow jumps to next theme (alpha); Down arrow jumps back to previous theme (minimal-slate).
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(title->property("text").toString(), QString("Alpha"));
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(title->property("text").toString(), QString("Minimal Slate"));

        // T cycles through all backdrop reveal effects (Wipe -> Fade -> Slide -> Zoom -> Instant -> Wipe).
        auto *revealLabel = item(window->contentItem(), "revealLabel");
        QVERIFY(revealLabel);
        QCOMPARE(revealLabel->property("text").toString(), QString("Wipe"));
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(revealLabel->property("text").toString(), QString("Fade"));
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(revealLabel->property("text").toString(), QString("Slide"));
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(revealLabel->property("text").toString(), QString("Zoom"));
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(revealLabel->property("text").toString(), QString("Instant"));
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(revealLabel->property("text").toString(), QString("Wipe"));

        // Clicking the reveal pill opens the 5-option dropdown; Down + Return picks Fade.
        auto *revealToggle = item(window->contentItem(), "revealToggle");
        auto *revealMenu = window->findChild<QObject *>("revealMenu");
        QVERIFY(revealToggle);
        QVERIFY(revealMenu);
        const QPoint revealCenter = revealToggle->mapToScene(QPointF(revealToggle->width() / 2.0, revealToggle->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, revealCenter);
        QTRY_VERIFY(revealMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!revealMenu->property("visible").toBool());
        QCOMPARE(revealLabel->property("text").toString(), QString("Fade"));

        // Clicking again and pressing Escape closes the dropdown without quitting.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, revealCenter);
        QTRY_VERIFY(revealMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!revealMenu->property("visible").toBool());
        QVERIFY(window->isVisible());

        // Space toggles Live preview pill text.
        auto *liveLabel = item(window->contentItem(), "liveLabel");
        QVERIFY(liveLabel);
        QCOMPARE(liveLabel->property("text").toString(), QString("Live"));
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(liveLabel->property("text").toString(), QString("Preview only"));

        // S opens the schedule dropdown; Down + Return picks 1h immediately.
        auto *scheduleMenu = window->findChild<QObject *>("scheduleMenu");
        auto *scheduleLabel = item(window->contentItem(), "scheduleLabel");
        QVERIFY(scheduleMenu);
        QVERIFY(scheduleLabel);
        QCOMPARE(scheduleLabel->property("text").toString(), QString("Schedule: Off"));
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(scheduleMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!scheduleMenu->property("visible").toBool());
        QCOMPARE(backend.rotationIntervalMinutes(), 60);
        QCOMPARE(scheduleLabel->property("text").toString(), QString("Every 1h"));
        QCOMPARE(scheduler->calls.last().state.intervalMinutes, 60);

        // S + Down x3 selects Custom…, opens customSchedulePopup, typing 3 + Return sets 3h.
        auto *customPopup = window->findChild<QObject *>("customSchedulePopup");
        QVERIFY(customPopup);
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(scheduleMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down); // 6h
        QTest::keyClick(window, Qt::Key_Down); // 12h
        QTest::keyClick(window, Qt::Key_Down); // Custom…
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(customPopup->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_3);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!customPopup->property("visible").toBool());
        QCOMPARE(backend.rotationIntervalMinutes(), 180);
        QCOMPARE(scheduleLabel->property("text").toString(), QString("Every 3h"));

        // B toggles Next boot immediately.
        QVERIFY(!backend.rotateOnNextBoot());
        QTest::keyClick(window, Qt::Key_B);
        QVERIFY(backend.rotateOnNextBoot());
        QCOMPARE(scheduler->calls.last().state, (ScheduleState{180, true}));

        // Escape inside the schedule dropdown closes it without quitting Swatch.
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(scheduleMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!scheduleMenu->property("visible").toBool());
        QVERIFY(window->isVisible());

        // Keep button caption reads on the accent: black on fallback yellow.
        auto *keepButton = item(window->contentItem(), "keepButton");
        QVERIFY(keepButton);
        QCOMPARE(keepButton->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Help overlay opens on ? and closes on Escape without quitting the app.
        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QVERIFY(window->isVisible());

        // G opens the all-themes thumbnail grid; Escape closes it without quitting.
        auto *themeGridFrame = item(window->contentItem(), "themeGridFrame");
        auto *themeGrid = item(window->contentItem(), "themeGrid");
        QVERIFY(themeGridFrame);
        QVERIFY(themeGrid);
        QVERIFY(!themeGridFrame->isVisible());
        QTest::keyClick(window, Qt::Key_G);
        QVERIFY(themeGridFrame->isVisible());
        QCOMPARE(themeGrid->property("count").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!themeGridFrame->isVisible());
        QVERIFY(window->isVisible());

        // G + Left + Return selects the previous theme (beta-night) from the grid and closes it.
        QTest::keyClick(window, Qt::Key_G);
        QVERIFY(themeGridFrame->isVisible());
        QTest::keyClick(window, Qt::Key_Left);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(!themeGridFrame->isVisible());
        QCOMPARE(title->property("text").toString(), QString("Beta Night"));

        // Move back to minimal-slate so the final Return assertion checks it.
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(title->property("text").toString(), QString("Minimal Slate"));

        // Return keeps the selected theme and closes the window.
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(applier->calls.last().themeSlug, QString("minimal-slate"));
        QVERIFY(applier->calls.last().keepAliveOnExit);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(SwatchTests)
#include "swatch_tests.moc"
