#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

class QSettings;

namespace arachnel::core {

class ExternalGames final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList shortcuts READ shortcuts NOTIFY shortcutsChanged)
    Q_PROPERTY(QVariantList preview READ preview NOTIFY previewChanged)
    Q_PROPERTY(int skipped READ skipped NOTIFY previewChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    static ExternalGames& instance();
    explicit ExternalGames(QSettings& settings);

    QVariantList shortcuts() const { return m_shortcuts; }
    QVariantList preview() const { return m_preview; }
    int skipped() const { return m_skipped; }
    bool scanning() const { return m_scanning; }
    QString error() const { return m_error; }

    static QVariantList discoverSteam(const QStringList& roots);
    static QUrl steamUrl(const QString& appId);

    Q_INVOKABLE void scanSteam(const QUrl& installation);
    Q_INVOKABLE bool addSteam(const QStringList& keys);
    Q_INVOKABLE bool addLocal(const QUrl& folder, const QUrl& executable);
    Q_INVOKABLE bool removeShortcut(const QString& key);
    Q_INVOKABLE bool play(const QString& key);
    Q_INVOKABLE void clearPreview();

signals:
    void shortcutsChanged();
    void previewChanged();
    void scanningChanged();
    void errorChanged();

private:
    bool save(QVariantList entries);
    void setError(const QString& message);

    QSettings& m_settings;
    QVariantList m_shortcuts;
    int m_skipped = 0;
    QVariantList m_preview;
    QString m_error;
    bool m_scanning = false;
};

} // namespace arachnel::core
