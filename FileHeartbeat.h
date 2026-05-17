#ifndef FILEHEARTBEAT_H
#define FILEHEARTBEAT_H

#include <QObject>
#include <QTimer>
#include <QFileSystemWatcher>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QDebug>

/**
 * @brief 文件心跳检测器
 *
 * 原理：每个进程定期 touch 自己的心跳文件（只更新修改时间），
 *       对方通过监听文件修改时间来判断本进程是否存活。
 *
 * 使用方式：
 *   进程A: FileHeartbeat hb("A", "/tmp/heartbeat_A", "/tmp/heartbeat_B");
 *   进程B: FileHeartbeat hb("B", "/tmp/heartbeat_B", "/tmp/heartbeat_A");
 *   connect(&hb, &FileHeartbeat::peerAlive, ...);
 *   connect(&hb, &FileHeartbeat::peerDead, ...);
 *   hb.start();
 */
class FileHeartbeat : public QObject
{
    Q_OBJECT

public:
    enum class PeerStatus {
        Unknown,    // 未检测到对方文件（可能还没启动）
        Alive,      // 对方存活
        Dead        // 对方已死（曾经存活过，但超时未更新）
    };
    Q_ENUM(PeerStatus)

    /**
     * @param selfId        本进程标识
     * @param selfFile      本进程心跳文件路径
     * @param peerFile      对方心跳文件路径
     * @param heartbeatMs   心跳间隔（多久 touch 一次自己的文件）
     * @param timeoutMs     判死超时（对方多久没更新认为已死）
     * @param parent
     */
    explicit FileHeartbeat(const QString &selfId,
                           const QString &selfFile,
                           const QString &peerFile,
                           int heartbeatMs = 5000,
                           int timeoutMs   = 15000,
                           QObject *parent = nullptr)
        : QObject(parent)
        , m_selfId(selfId)
        , m_selfFile(selfFile)
        , m_peerFile(peerFile)
        , m_heartbeatMs(heartbeatMs)
        , m_timeoutMs(timeoutMs)
        , m_peerStatus(PeerStatus::Unknown)
    {
        Q_ASSERT(timeoutMs >= heartbeatMs * 2);  // 超时至少是心跳的2倍
    }

    ~FileHeartbeat() override
    {
        stop();
    }

    void start()
    {
        // 1) 创建自己的心跳文件（如果不存在）
        touchSelfFile();

        // 2) 定时 touch 自己的文件
        connect(&m_heartbeatTimer, &QTimer::timeout, this, &FileHeartbeat::touchSelfFile);
        m_heartbeatTimer.start(m_heartbeatMs);

        // 3) QFileSystemWatcher 监听对方文件（通知机制，快但可能丢）
        if (!m_peerFile.isEmpty()) {
            QFileInfo peerInfo(m_peerFile);
            if (peerInfo.absoluteDir().exists()) {
                if (peerInfo.exists()) {
                    m_watcher.addPath(m_peerFile);
                } else {
                    m_watcher.addPath(peerInfo.absolutePath());
                }
            }
            connect(&m_watcher, &QFileSystemWatcher::fileChanged,
                    this, &FileHeartbeat::onPeerFileChanged);
            connect(&m_watcher, &QFileSystemWatcher::directoryChanged,
                    this, &FileHeartbeat::onDirectoryChanged);
        }

        // 4) 定时轮询检测对方存活（兜底机制，防止 watcher 丢事件）
        connect(&m_checkTimer, &QTimer::timeout, this, &FileHeartbeat::checkPeerAlive);
        m_checkTimer.start(m_heartbeatMs);

        // 5) 首次立即检测一次
        checkPeerAlive();

        qDebug() << "[" << m_selfId << "] Heartbeat started:"
                 << "self=" << m_selfFile
                 << "peer=" << m_peerFile
                 << "interval=" << m_heartbeatMs << "ms"
                 << "timeout=" << m_timeoutMs << "ms";
    }

    void stop()
    {
        m_heartbeatTimer.stop();
        m_checkTimer.stop();
        qDebug() << "[" << m_selfId << "] Heartbeat stopped";
    }

    PeerStatus peerStatus() const { return m_peerStatus; }

    QString selfFile() const { return m_selfFile; }
    QString peerFile() const { return m_peerFile; }

signals:
    void peerAlive();
    void peerDead();
    void peerStatusChanged(PeerStatus status);

private:
    /**
     * 更新自己心跳文件的修改时间（touch）
     * Qt 6.5+ 使用 QFile::setFileTime，仅修改 mtime 不改内容
     */
    void touchSelfFile()
    {
        if (!QFile::exists(m_selfFile)) {
            QFile f(m_selfFile);
            if (!f.open(QIODevice::WriteOnly)) {
                qWarning() << "[" << m_selfId << "] Failed to create heartbeat file:"
                           << m_selfFile << f.errorString();
                return;
            }
            f.close();
            qDebug() << "[" << m_selfId << "] Created heartbeat file:" << m_selfFile;
            return;
        }

        // Qt 6.5+ 方式 —— 直接设置文件修改时间
        QFile f(m_selfFile);
        if (f.open(QIODevice::ReadWrite)) {
            if (!f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime)) {
                qWarning() << "[" << m_selfId << "] Failed to set file time:" << m_selfFile;
            }
            f.close();
        } else {
            qWarning() << "[" << m_selfId << "] Failed to open heartbeat file for touch:"
                       << m_selfFile << f.errorString();
        }
    }

    void onPeerFileChanged(const QString &path)
    {
        if (path != m_peerFile) return;

        // Windows 上文件被修改后 watcher 可能自动移除，需要重新添加
        if (QFile::exists(path) && !m_watcher.files().contains(path)) {
            m_watcher.addPath(path);
        }

        checkPeerAlive();
    }

    void onDirectoryChanged(const QString &path)
    {
        Q_UNUSED(path)

        if (QFile::exists(m_peerFile) && !m_watcher.files().contains(m_peerFile)) {
            m_watcher.addPath(m_peerFile);
        }

        checkPeerAlive();
    }

    void checkPeerAlive()
    {
        QFileInfo info(m_peerFile);

        if (!info.exists()) {
            if (m_peerStatus == PeerStatus::Alive) {
                updatePeerStatus(PeerStatus::Dead);
            }
            return;
        }

        qint64 lastModifiedMs = info.lastModified().toMSecsSinceEpoch();
        qint64 nowMs = QDateTime::currentDateTime().toMSecsSinceEpoch();
        qint64 elapsedMs = nowMs - lastModifiedMs;

        if (elapsedMs > m_timeoutMs) {
            updatePeerStatus(PeerStatus::Dead);
        } else {
            updatePeerStatus(PeerStatus::Alive);
        }
    }

    void updatePeerStatus(PeerStatus newStatus)
    {
        if (m_peerStatus == newStatus) return;

        PeerStatus oldStatus = m_peerStatus;
        m_peerStatus = newStatus;

        qDebug() << "[" << m_selfId << "] Peer status:"
                 << static_cast<int>(oldStatus) << "->" << static_cast<int>(newStatus);

        switch (newStatus) {
        case PeerStatus::Alive:
            emit peerAlive();
            break;
        case PeerStatus::Dead:
            emit peerDead();
            break;
        default:
            break;
        }
        emit peerStatusChanged(newStatus);
    }

private:
    QString m_selfId;
    QString m_selfFile;
    QString m_peerFile;
    int     m_heartbeatMs;
    int     m_timeoutMs;

    QTimer  m_heartbeatTimer;
    QTimer  m_checkTimer;
    QFileSystemWatcher m_watcher;

    PeerStatus m_peerStatus;
};

#endif // FILEHEARTBEAT_H
