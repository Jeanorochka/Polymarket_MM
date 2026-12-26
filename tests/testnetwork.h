#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <cstring>
#include <utility>

class TestReply : public QNetworkReply
{
public:
    TestReply(const QNetworkRequest &request, QObject *parent)
        : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        open(ReadOnly);
    }

    void abort() override { cancelled = true; } // A late finished() is still possible.
    bool cancelled = false;

    void finish(int code, QByteArray body = {})
    {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
        if (code == 0)
            setError(TimeoutError, "Timeout");
        m_body = std::move(body);
        setFinished(true);
        emit finished();
    }

protected:
    qint64 readData(char *data, qint64 length) override
    {
        if (m_body.isEmpty())
            return -1;
        const auto count = qMin<qint64>(length, m_body.size());
        std::memcpy(data, m_body.constData(), count);
        m_body.remove(0, count);
        return count;
    }

private:
    QByteArray m_body;
};

class TestNetwork : public QNetworkAccessManager
{
public:
    TestReply *last = nullptr;

protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &req, QIODevice *) override
    {
        last = new TestReply(req, this);
        return last;
    }
};
