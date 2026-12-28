#include "data/EwsSource.h"
#include "data/SeedLinkSource.h"

#include <QtEndian>
#include <QtTest>

using namespace sw;

namespace {

/// SeedLink v3 数据包：'S','L' + 6 位 ASCII 序号 + miniSEED 记录
QByteArray miniSeedRecord(int length)
{
    QByteArray record(length, '\0');
    record.replace(0, 6, QByteArrayLiteral("000001"));
    record[6] = 'D';
    record.replace(8, 4, QByteArrayLiteral("TEST"));
    record.replace(13, 2, QByteArrayLiteral("00"));
    record.replace(15, 3, QByteArrayLiteral("BHZ"));
    record.replace(18, 2, QByteArrayLiteral("XX"));
    record[30] = char(0);
    record[31] = char(1);
    record[39] = char(1);        // blockette 个数
    record[44] = char(0);
    record[45] = char(64);       // 数据段起点
    record[46] = char(0);
    record[47] = char(48);       // 首个 blockette 位置
    record[48] = char(0x03);
    record[49] = char(0xE8);     // blockette 1000
    record[52] = char(4);        // float32
    record[53] = char(1);        // 大端
    int exponent = 0;
    while ((1 << exponent) < length)
        ++exponent;
    record[54] = char(exponent);
    return record;
}

QByteArray seedLinkPacket(const QByteArray &payload, const char *sequence = "0001AB")
{
    QByteArray packet("SL");
    packet.append(sequence);
    packet.append(payload);
    return packet;
}

QByteArray ewsPacket(const QString &station, const QString &channel, const QString &network,
                     const QString &location, qint64 startSeconds, const QVector<qint32> &samples)
{
    QByteArray packet(64 + samples.size() * 4, '\0');
    qToBigEndian<qint32>(7, reinterpret_cast<uchar *>(packet.data()));               // pin
    qToBigEndian<qint32>(qint32(samples.size() * 4),
                         reinterpret_cast<uchar *>(packet.data() + 4));              // bytes
    qToBigEndian<quint32>(quint32(startSeconds >> 32),
                          reinterpret_cast<uchar *>(packet.data() + 8));
    qToBigEndian<quint32>(quint32(startSeconds & 0xFFFFFFFF),
                          reinterpret_cast<uchar *>(packet.data() + 12));
    qToBigEndian<quint32>(quint32(startSeconds >> 32),
                          reinterpret_cast<uchar *>(packet.data() + 16));
    qToBigEndian<quint32>(quint32(startSeconds & 0xFFFFFFFF),
                          reinterpret_cast<uchar *>(packet.data() + 20));

    const QByteArray sta = station.toLatin1();
    const QByteArray cha = channel.toLatin1();
    const QByteArray net = network.toLatin1();
    const QByteArray loc = location.toLatin1();
    for (int i = 0; i < qMin(8, sta.size()); ++i)
        packet[24 + i] = sta.at(i);
    for (int i = 0; i < qMin(4, cha.size()); ++i)
        packet[32 + i] = cha.at(i);
    for (int i = 0; i < qMin(4, net.size()); ++i)
        packet[36 + i] = net.at(i);
    for (int i = 0; i < qMin(3, loc.size()); ++i)
        packet[40 + i] = loc.at(i);

    for (int i = 0; i < samples.size(); ++i)
        qToBigEndian<qint32>(samples.at(i),
                             reinterpret_cast<uchar *>(packet.data() + 64 + i * 4));
    return packet;
}

} // namespace

class ProtocolTest : public QObject
{
    Q_OBJECT

private slots:
    void seedLinkPacketSplitting()
    {
        QByteArray buffer;
        buffer.append(QByteArrayLiteral("OK\r\n"));
        buffer.append(seedLinkPacket(miniSeedRecord(512)));
        buffer.append(QByteArrayLiteral("ERROR\r\n"));

        const QVector<SeedLinkSource::Packet> packets = SeedLinkSource::splitPackets(buffer);
        QCOMPARE(packets.size(), 3);
        QCOMPARE(packets.at(0).type, 'I');
        QCOMPARE(packets.at(0).payload, QByteArrayLiteral("OK"));
        QCOMPARE(packets.at(1).type, 'D');
        QCOMPARE(packets.at(1).payload.size(), 512);
        QCOMPARE(packets.at(1).payload.at(6), 'D');
        QCOMPARE(packets.at(2).type, 'I');
        QVERIFY(buffer.isEmpty());
    }

    void seedLinkPartialPacketRetained()
    {
        const QByteArray full = seedLinkPacket(miniSeedRecord(1024));
        QByteArray buffer = full.left(120);

        QVector<SeedLinkSource::Packet> packets = SeedLinkSource::splitPackets(buffer);
        QVERIFY(packets.isEmpty());
        QCOMPARE(buffer.size(), 120);

        buffer.append(full.mid(120));
        packets = SeedLinkSource::splitPackets(buffer);
        QCOMPARE(packets.size(), 1);
        QCOMPARE(packets.first().payload.size(), 1024);
    }

    void ewsMenuParsing()
    {
        const QByteArray menu = QByteArrayLiteral(
            "TEST BHZ IU 00 20250101000000 20250101001000 100 3\r\n"
            "TEST BHN IU 00 20250101000000 20250101001000 100 4\r\n"
            "OTHER HHZ SW -- 20250101000000 20250101001000 50 9\r\n");

        const QVector<EwsSource::MenuEntry> entries = EwsSource::parseMenu(menu);
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).id.station, QStringLiteral("TEST"));
        QCOMPARE(entries.at(0).id.channel, QStringLiteral("BHZ"));
        QCOMPARE(entries.at(0).pin, 3);
        QCOMPARE(entries.at(0).rate, 100.0);
        QCOMPARE(entries.at(0).startMs, 1735689600000LL);
        QCOMPARE(entries.at(2).id.location, QString());
    }

    void ewsDataFrameParsing()
    {
        QByteArray raw = ewsPacket(QStringLiteral("TEST"), QStringLiteral("BHZ"),
                                   QStringLiteral("IU"), QStringLiteral("00"), 1735689600,
                                   {10, -20, 30, -40});

        int consumed = 0;
        QVector<EwsSource::DataPacket> packets = EwsSource::parseDataFrames(raw, &consumed);
        QCOMPARE(packets.size(), 1);
        QCOMPARE(consumed, raw.size());
        QCOMPARE(packets.first().id.station, QStringLiteral("TEST"));
        QCOMPARE(packets.first().id.channel, QStringLiteral("BHZ"));
        QCOMPARE(packets.first().startMs, 1735689600000LL);
        QCOMPARE(packets.first().samples.size(), 4);
        QCOMPARE(packets.first().samples.at(1), -20.0f);

        // 半包应等待后续字节
        raw = raw.left(70);
        packets = EwsSource::parseDataFrames(raw, &consumed);
        QVERIFY(packets.isEmpty());
        QCOMPARE(consumed, 0);
    }

    void ewsRequestTimeFormat()
    {
        QCOMPARE(EwsSource::formatRequestTime(1735689600000LL), QStringLiteral("20250101000000"));
    }
};

QTEST_MAIN(ProtocolTest)
#include "tst_protocols.moc"
