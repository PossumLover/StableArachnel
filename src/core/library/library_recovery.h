#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>

namespace arachnel::core {

class LibraryStore;

class LibraryRecovery final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(int backupCount READ backupCount NOTIFY changed)
    Q_PROPERTY(QDateTime backupDate READ backupDate NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    static LibraryRecovery& instance();

    bool pending() const;
    // -1 means no usable backup; an empty JSON array is a valid generation.
    int backupCount() const { return m_backupCount; }
    QDateTime backupDate() const { return m_backupDate; }
    QString error() const { return m_error; }

    Q_INVOKABLE void restore();
    Q_INVOKABLE void startEmpty();
    Q_INVOKABLE void retry();

signals:
    void changed();
    void recovered();

private:
    friend class LibraryStore;
    LibraryRecovery() = default;
    void offer(LibraryStore* store, const QString& error);
    void resolve(bool useBackup);
    void reset();
    void fail(const QString& error);

    QPointer<LibraryStore> m_store;
    QMetaObject::Connection m_destroyed;
    int m_backupCount = -1;
    QDateTime m_backupDate;
    QByteArray m_backupHash;
    QString m_error;
};

} // namespace arachnel::core
