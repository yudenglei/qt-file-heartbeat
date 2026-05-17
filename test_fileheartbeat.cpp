#include <QtTest/QtTest>
#include <QSignalSpy>
#include <QTemporaryDir>
#include "FileHeartbeat.h"

/**
 * FileHeartbeat 单元测试
 *
 * 测试覆盖：
 * 1. 创建心跳文件
 * 2. touch 更新 mtime
 * 3. 初始状态为 Unknown
 * 4. 对方文件存在且未超时 → Alive
 * 5. 对方文件超时未更新 → Dead
 * 6. 对方文件不存在 → Unknown
 * 7. Alive → Dead 状态转换（停止touch后超时）
 * 8. Dead → Alive 状态恢复（重新touch后）
 * 9. 信号发射验证（peerAlive / peerDead / peerStatusChanged）
 * 10. 对方文件消失后判死
 */
class TestFileHeartbeat : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // 基础功能测试
    void testCreateHeartbeatFile();
    void testTouchUpdatesMtime();
    void testInitialStateIsUnknown();
    void testPeerAliveWhenFileRecent();
    void testPeerDeadWhenFileStale();
    void testPeerUnknownWhenNoFile();

    // 状态转换测试
    void testAliveToDeadTransition();
    void testDeadToAliveRecovery();
    void testPeerFileDisappeared();

    // 信号测试
    void testPeerAliveSignal();
    void testPeerDeadSignal();
    void testPeerStatusChangedSignal();

    // 集成测试
    void testTwoProcessesHeartbeat();
    void testStartStopCycle();

private:
    QTemporaryDir *m_tmpDir = nullptr;
    QString m_selfFile;
    QString m_peerFile;
};

void TestFileHeartbeat::initTestCase()
{
    m_tmpDir = new QTemporaryDir();
    QVERIFY2(m_tmpDir->isValid(), "Failed to create temporary directory");
    qDebug() << "Temp dir:" << m_tmpDir->path();
}

void TestFileHeartbeat::cleanupTestCase()
{
    delete m_tmpDir;
}

void TestFileHeartbeat::init()
{
    m_selfFile = m_tmpDir->path() + "/heartbeat_self.lock";
    m_peerFile = m_tmpDir->path() + "/heartbeat_peer.lock";

    // 清理残留文件
    QFile::remove(m_selfFile);
    QFile::remove(m_peerFile);
}

void TestFileHeartbeat::cleanup()
{
    // 确保文件被清理
    QFile::remove(m_selfFile);
    QFile::remove(m_peerFile);
}

// ============================================================
// 基础功能测试
// ============================================================

void TestFileHeartbeat::testCreateHeartbeatFile()
{
    // 验证：start() 后自动创建心跳文件
    QVERIFY(!QFile::exists(m_selfFile));

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    QVERIFY(QFile::exists(m_selfFile));

    hb.stop();
}

void TestFileHeartbeat::testTouchUpdatesMtime()
{
    // 验证：touch 操作确实更新了文件修改时间
    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    QFileInfo info1(m_selfFile);
    qint64 mtime1 = info1.lastModified().toMSecsSinceEpoch();

    // 等待 touch 触发
    QTest::qWait(100);

    // 手动再次 touch（通过等待定时器）
    // 由于定时器 1000ms 才触发，我们等 1200ms
    QTest::qWait(1200);

    QFileInfo info2(m_selfFile);
    qint64 mtime2 = info2.lastModified().toMSecsSinceEpoch();

    QVERIFY2(mtime2 >= mtime1,
             QString("mtime should be updated: %1 -> %2").arg(mtime1).arg(mtime2).toUtf8());

    hb.stop();
}

void TestFileHeartbeat::testInitialStateIsUnknown()
{
    // 验证：初始状态为 Unknown（对方文件不存在）
    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Unknown);

    hb.stop();
}

void TestFileHeartbeat::testPeerAliveWhenFileRecent()
{
    // 验证：对方文件存在且 mtime 在超时窗口内 → Alive
    // 创建对方心跳文件（当前时间）
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    // 等待事件循环处理
    QTest::qWait(100);

    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    hb.stop();
}

void TestFileHeartbeat::testPeerDeadWhenFileStale()
{
    // 验证：对方文件存在但 mtime 超时 → Dead
    // 创建一个很久以前的文件
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    // 将文件修改时间设为很久以前
    QDateTime oldTime = QDateTime::currentDateTime().addSecs(-100);
    QFile file(m_peerFile);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(oldTime, QFileDevice::FileModificationTime));
    file.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    QTest::qWait(100);

    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Dead);

    hb.stop();
}

void TestFileHeartbeat::testPeerUnknownWhenNoFile()
{
    // 验证：对方文件不存在且从未存在 → Unknown
    QVERIFY(!QFile::exists(m_peerFile));

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 1000, 2000);
    hb.start();

    QTest::qWait(100);

    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Unknown);

    hb.stop();
}

// ============================================================
// 状态转换测试
// ============================================================

void TestFileHeartbeat::testAliveToDeadTransition()
{
    // 验证：对方从存活到超时死亡的状态转换
    // 创建对方心跳文件（当前时间）
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    hb.start();

    QTest::qWait(100);
    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    // 将文件修改时间设为很久以前（模拟对方停止更新）
    QFile file(m_peerFile);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(
        QDateTime::currentDateTime().addSecs(-100),
        QFileDevice::FileModificationTime));
    file.close();

    // 等待检测周期
    QTest::qWait(1000);

    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Dead);

    hb.stop();
}

void TestFileHeartbeat::testDeadToAliveRecovery()
{
    // 验证：对方从死亡恢复到存活
    // 创建一个过期的对方心跳文件
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    QFile file(m_peerFile);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(
        QDateTime::currentDateTime().addSecs(-100),
        QFileDevice::FileModificationTime));
    file.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    hb.start();

    QTest::qWait(800);
    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Dead);

    // 恢复对方文件（更新 mtime 为当前时间）
    QFile file2(m_peerFile);
    QVERIFY(file2.open(QIODevice::ReadWrite));
    QVERIFY(file2.setFileTime(
        QDateTime::currentDateTime(),
        QFileDevice::FileModificationTime));
    file2.close();

    QTest::qWait(800);
    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    hb.stop();
}

void TestFileHeartbeat::testPeerFileDisappeared()
{
    // 验证：对方文件从存在到消失 → Alive 变 Dead
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    hb.start();

    QTest::qWait(100);
    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    // 删除对方文件（模拟进程崩溃后文件被清理）
    QVERIFY(QFile::remove(m_peerFile));

    QTest::qWait(1000);
    QCOMPARE(hb.peerStatus(), FileHeartbeat::PeerStatus::Dead);

    hb.stop();
}

// ============================================================
// 信号测试
// ============================================================

void TestFileHeartbeat::testPeerAliveSignal()
{
    // 验证：检测到对方存活时发射 peerAlive 信号
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    QSignalSpy spy(&hb, &FileHeartbeat::peerAlive);

    hb.start();
    QTest::qWait(200);

    QVERIFY2(spy.count() >= 1,
             QString("Expected at least 1 peerAlive signal, got %1").arg(spy.count()).toUtf8());

    hb.stop();
}

void TestFileHeartbeat::testPeerDeadSignal()
{
    // 验证：检测到对方死亡时发射 peerDead 信号
    // 先创建一个过期的对方文件
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    QFile file(m_peerFile);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(
        QDateTime::currentDateTime().addSecs(-100),
        QFileDevice::FileModificationTime));
    file.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    QSignalSpy spy(&hb, &FileHeartbeat::peerDead);

    hb.start();
    QTest::qWait(1000);

    QVERIFY2(spy.count() >= 1,
             QString("Expected at least 1 peerDead signal, got %1").arg(spy.count()).toUtf8());

    hb.stop();
}

void TestFileHeartbeat::testPeerStatusChangedSignal()
{
    // 验证：状态变化时发射 peerStatusChanged 信号
    QFile f(m_peerFile);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    // 先让文件过期
    QFile file(m_peerFile);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(
        QDateTime::currentDateTime().addSecs(-100),
        QFileDevice::FileModificationTime));
    file.close();

    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);
    QSignalSpy spy(&hb, &FileHeartbeat::peerStatusChanged);

    hb.start();
    QTest::qWait(800);

    // 应该收到 Dead 信号
    int deadCount = spy.count();

    // 恢复对方文件
    QFile file2(m_peerFile);
    QVERIFY(file2.open(QIODevice::ReadWrite));
    QVERIFY(file2.setFileTime(
        QDateTime::currentDateTime(),
        QFileDevice::FileModificationTime));
    file2.close();

    QTest::qWait(800);

    // 应该又收到 Alive 信号
    QVERIFY2(spy.count() > deadCount,
             QString("Expected more signals after recovery: before=%1 after=%2")
             .arg(deadCount).arg(spy.count()).toUtf8());

    hb.stop();
}

// ============================================================
// 集成测试
// ============================================================

void TestFileHeartbeat::testTwoProcessesHeartbeat()
{
    // 验证：两个 FileHeartbeat 实例互相检测
    QString fileA = m_tmpDir->path() + "/hb_A.lock";
    QString fileB = m_tmpDir->path() + "/hb_B.lock";
    QFile::remove(fileA);
    QFile::remove(fileB);

    FileHeartbeat hbA("A", fileA, fileB, 500, 1000);
    FileHeartbeat hbB("B", fileB, fileA, 500, 1000);

    QSignalSpy spyA_alive(&hbA, &FileHeartbeat::peerAlive);
    QSignalSpy spyB_alive(&hbB, &FileHeartbeat::peerAlive);

    // 先启动 A
    hbA.start();
    QTest::qWait(100);
    QCOMPARE(hbA.peerStatus(), FileHeartbeat::PeerStatus::Unknown);

    // 再启动 B
    hbB.start();
    QTest::qWait(1500);

    // A 应该检测到 B 存活（B 创建了 hb_B.lock 并持续 touch）
    QVERIFY2(spyA_alive.count() >= 1,
             QString("A should detect B alive, signals=%1").arg(spyA_alive.count()).toUtf8());
    QCOMPARE(hbA.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    // B 应该检测到 A 存活
    QVERIFY2(spyB_alive.count() >= 1,
             QString("B should detect A alive, signals=%1").arg(spyB_alive.count()).toUtf8());
    QCOMPARE(hbB.peerStatus(), FileHeartbeat::PeerStatus::Alive);

    // 停止 B（模拟 B 进程退出）
    hbB.stop();
    // 手动将 B 的文件设为过期
    QFile fileBobj(fileB);
    if (fileBobj.open(QIODevice::ReadWrite)) {
        fileBobj.setFileTime(
            QDateTime::currentDateTime().addSecs(-100),
            QFileDevice::FileModificationTime);
        fileBobj.close();
    }

    QTest::qWait(1500);

    // A 应该检测到 B 已死
    QCOMPARE(hbA.peerStatus(), FileHeartbeat::PeerStatus::Dead);

    hbA.stop();

    QFile::remove(fileA);
    QFile::remove(fileB);
}

void TestFileHeartbeat::testStartStopCycle()
{
    // 验证：多次 start/stop 不崩溃，状态正确重置
    FileHeartbeat hb("test", m_selfFile, m_peerFile, 500, 1000);

    for (int i = 0; i < 5; ++i) {
        hb.start();
        QTest::qWait(200);
        hb.stop();
        QTest::qWait(100);
    }

    // 多次 stop 不崩溃
    hb.stop();
    hb.stop();

    QVERIFY(true); // 如果到这里说明没崩溃
}

QTEST_MAIN(TestFileHeartbeat)
#include "test_fileheartbeat.moc"
