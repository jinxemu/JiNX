// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cerrno>
#include <cstdlib>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QSocketNotifier>
#include <QString>

#include "qt_common/in_game_menu_channel.h"

namespace QtCommon {

namespace {

/// A line longer than this is not one of ours; the link is dropped rather than buffering forever.
constexpr qsizetype kMaxLine = 64 * 1024;

} // namespace

InGameMenuChannel::InGameMenuChannel(int descriptor, QObject* parent) : QObject(parent), fd(descriptor) {
    if (fd < 0) {
        return;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &InGameMenuChannel::OnReadable);
}

InGameMenuChannel::~InGameMenuChannel() {
    if (fd >= 0) {
        ::close(fd);
    }
}

bool InGameMenuChannel::MakePair(int fds[2]) {
    return socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) == 0;
}

void InGameMenuChannel::KeepAcrossExec(int descriptor) {
    fcntl(descriptor, F_SETFD, 0);
}

int InGameMenuChannel::TakeFromEnvironment() {
    const QByteArray value = qgetenv(kEnvName);
    if (value.isEmpty()) {
        return -1;
    }
    qunsetenv(kEnvName);
    bool ok = false;
    const int found = value.toInt(&ok);
    if (!ok || found < 3 || fcntl(found, F_GETFD) == -1) {
        return -1;
    }
    // Only a socket is ours; any other descriptor with that number is left alone
    int type = 0;
    socklen_t length = sizeof(type);
    if (getsockopt(found, SOL_SOCKET, SO_TYPE, &type, &length) != 0 || type != SOCK_STREAM) {
        return -1;
    }
    return found;
}

QByteArray InGameMenuChannel::Encode(const QStringList& fields) {
    QByteArray line;
    for (const QString& field : fields) {
        if (!line.isEmpty()) {
            line += ' ';
        }
        // An empty field would vanish between two spaces: "%" alone stands for it
        line += field.isEmpty() ? QByteArray("%") : field.toUtf8().toPercentEncoding();
    }
    line += '\n';
    return line;
}

QStringList InGameMenuChannel::Decode(const QByteArray& line) {
    QStringList fields;
    for (const QByteArray& part : line.trimmed().split(' ')) {
        if (part.isEmpty()) {
            continue;
        }
        fields.push_back(part == "%" ? QString() : QString::fromUtf8(QByteArray::fromPercentEncoding(part)));
    }
    return fields;
}

bool InGameMenuChannel::Send(const QStringList& fields) {
    if (fd < 0) {
        return false;
    }
    const QByteArray line = Encode(fields);
    qsizetype done = 0;
    while (done < line.size()) {
        // MSG_NOSIGNAL: a closed other end must not end this process with SIGPIPE
        const ssize_t sent = ::send(fd, line.constData() + done, static_cast<size_t>(line.size() - done),
                                    MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            Close();
            return false;
        }
        done += sent;
    }
    return true;
}

void InGameMenuChannel::OnReadable() {
    char chunk[4096];
    const ssize_t got = ::recv(fd, chunk, sizeof(chunk), 0);
    if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
        return;
    }
    if (got <= 0) {
        Close();
        return;
    }
    buffer.append(chunk, got);
    qsizetype end = 0;
    while ((end = buffer.indexOf('\n')) >= 0) {
        const QByteArray line = buffer.left(end);
        buffer.remove(0, end + 1);
        const QStringList fields = Decode(line);
        if (!fields.isEmpty()) {
            emit Received(fields);
        }
        if (fd < 0) {
            return; // a handler closed the link
        }
    }
    if (buffer.size() > kMaxLine) {
        Close();
    }
}

void InGameMenuChannel::Close() {
    if (fd < 0) {
        return;
    }
    if (notifier) {
        notifier->setEnabled(false);
        notifier->deleteLater();
        notifier = nullptr;
    }
    ::close(fd);
    fd = -1;
    buffer.clear();
    emit Closed();
}

} // namespace QtCommon
