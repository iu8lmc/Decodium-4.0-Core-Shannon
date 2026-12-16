#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTextStream>
#include <QThreadPool>
#include <QString>
#include <QVariantMap>
#include <QRunnable>
#include "DecodiumProfileSettings.h"
#include <utility>

static QThreadPool& decodeTextLogThreadPool()
{
    static QThreadPool* pool = [] {
        auto* configured = new QThreadPool;
        configured->setMaxThreadCount(1);
        configured->setExpiryTimeout(30000);
        return configured;
    }();
    return *pool;
}

static QThreadPool& settingsWriteThreadPool()
{
    static QThreadPool* pool = [] {
        auto* configured = new QThreadPool;
        configured->setMaxThreadCount(1);
        configured->setExpiryTimeout(30000);
        return configured;
    }();
    return *pool;
}

QThreadPool& decodiumBridgeSettingsWriteThreadPool()
{
    return settingsWriteThreadPool();
}

void decodiumBridgeWriteProfileSettingsAsync(QString profileName, QVariantMap values)
{
    if (values.isEmpty()) {
        return;
    }

    // Keep QSettings construction, use and destruction on the same worker
    // thread.  The single-thread pool also preserves the order of quick UI
    // toggles while keeping profile INI writes off the event loop.
    settingsWriteThreadPool().start(QRunnable::create(
        [profileName = std::move(profileName), values = std::move(values)]() {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("Decodium"), QStringLiteral("Decodium3"));
        if (!profileName.trimmed().isEmpty()) {
            // Snapshot the selected profile before queuing the write. A
            // profile change made while this task waits must not redirect an
            // earlier button action into the new profile.
            decodium::ensureSettingsProfileInitialized(profileName);
            settings.beginGroup(profileName);
            bool const directProfileExists =
                settings.value(QStringLiteral("_ProfileSettingsInitialized"), false).toBool()
                || !settings.allKeys().isEmpty() || !settings.childGroups().isEmpty();
            settings.endGroup();
            if (!directProfileExists) {
                settings.beginGroup(QStringLiteral("MultiSettings"));
            }
            settings.beginGroup(profileName);
        }
        for (auto it = values.constBegin(); it != values.constEnd(); ++it) {
            const QString key = it.key().trimmed();
            if (!key.isEmpty()) {
                settings.setValue(key, it.value());
            }
        }
        while (!settings.group().isEmpty()) {
            settings.endGroup();
        }
        settings.sync();
    }));
}

static void appendDecodeTextBatchesAsync(QString primaryPath,
                                         QString primaryText,
                                         QString legacyPath,
                                         QString legacyText)
{
    if (primaryText.isEmpty() && legacyText.isEmpty()) {
        return;
    }
    decodeTextLogThreadPool().start(
        [primaryPath = std::move(primaryPath),
         primaryText = std::move(primaryText),
         legacyPath = std::move(legacyPath),
         legacyText = std::move(legacyText)]() {
        auto appendText = [](QString const& path, QString const& text) {
            if (path.isEmpty() || text.isEmpty()) {
                return;
            }
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile file(path);
            if (!file.open(QIODevice::Append | QIODevice::Text)) {
                return;
            }
            QTextStream out(&file);
            out << text;
        };

        // logAllTxtPath commonly aliases legacyAllTxtPath. One write keeps
        // the previous batch order while avoiding two file opens per decode.
        if (!primaryPath.isEmpty() && primaryPath == legacyPath) {
            appendText(primaryPath, primaryText + legacyText);
            return;
        }
        appendText(primaryPath, primaryText);
        appendText(legacyPath, legacyText);
    });
}

void decodiumBridgeAppendDecodeTextBatchesAsync(QString a, QString b, QString c, QString d)
{
    appendDecodeTextBatchesAsync(std::move(a), std::move(b), std::move(c), std::move(d));
}

