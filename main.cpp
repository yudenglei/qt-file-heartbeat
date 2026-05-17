#include "FileHeartbeat.h"
#include <QCoreApplication>
#include <QDebug>

/**
 * 演示：启动后监控对方进程的心跳文件
 *
 * 运行方式：
 *   终端1: ./file_heartbeat A          (进程A)
 *   终端2: ./file_heartbeat B          (进程B)
 *   Ctrl+C 任意一个 → 另一个会检测到对方已死
 */
int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    if (argc < 2) {
        qCritical() << "Usage: file_heartbeat <A|B>";
        return 1;
    }

    QString identity = QString::fromLocal8Bit(argv[1]).toUpper();
    QString selfFile, peerFile;

    if (identity == "A") {
        selfFile = "heartbeat_A.lock";
        peerFile = "heartbeat_B.lock";
    } else if (identity == "B") {
        selfFile = "heartbeat_B.lock";
        peerFile = "heartbeat_A.lock";
    } else {
        qCritical() << "Identity must be A or B";
        return 1;
    }

    FileHeartbeat hb(identity, selfFile, peerFile,
                      5000,   // 每5s touch一次
                      15000); // 15s未更新判死

    QObject::connect(&hb, &FileHeartbeat::peerAlive, [&]() {
        qDebug() << "✅ [" << identity << "] Peer is ALIVE";
    });

    QObject::connect(&hb, &FileHeartbeat::peerDead, [&]() {
        qWarning() << "❌ [" << identity << "] Peer is DEAD!";
    });

    QObject::connect(&hb, &FileHeartbeat::peerStatusChanged,
                     [&](FileHeartbeat::PeerStatus status) {
        qDebug() << "   Status changed to:" << static_cast<int>(status);
    });

    hb.start();

    qDebug() << "Process" << identity << "running. Press Ctrl+C to exit.";
    return app.exec();
}
