#pragma once

#include <QByteArray>
#include <QtGlobal>

class QKxCRC
{
public:
    static quint32 crc32(const QByteArray &data)
    {
        quint32 crc = 0xFFFFFFFFu;
        const uchar *bytes = reinterpret_cast<const uchar *>(data.constData());
        const int len = data.size();
        for (int i = 0; i < len; ++i) {
            crc ^= bytes[i];
            for (int bit = 0; bit < 8; ++bit) {
                if (crc & 1u) {
                    crc = (crc >> 1) ^ 0xEDB88320u;
                } else {
                    crc >>= 1;
                }
            }
        }
        return ~crc;
    }
};
