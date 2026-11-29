// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>

class QSocketNotifier;

namespace QtCommon {

/// The line link between a running game (`JiNX -f -g`) and the touch front end's in-game menu.
/// One end of a Unix socket pair; the other process finds its end in JINX_MENU_FD. A message is
/// one line of fields; each field is percent-encoded, so spaces, tabs and new lines in a value
/// (a game title) cannot split it. Writes are small and done at once; reads come in through the
/// event loop.
///
/// Game to menu:  open <title id, 16 hex> <own settings 0|1> <title>
///                state <standard|turbo|slow> <limit on 0|1> <speed %> <turbo %> <slow %>
/// Menu to game:  resume | exit | speed <standard|turbo|slow>
///                set <global|game> <key> <value> | unset <key>
class InGameMenuChannel : public QObject {
    Q_OBJECT

public:
    /// The environment variable that hands a child process its end of the pair.
    static constexpr const char* kEnvName = "JINX_MENU_FD";

    /// Takes ownership of `descriptor` (closed with this object).
    explicit InGameMenuChannel(int descriptor, QObject* parent = nullptr);
    ~InGameMenuChannel() override;

    bool IsOpen() const {
        return fd >= 0;
    }
    /// Sends one message. Returns false when the other end is gone.
    bool Send(const QStringList& fields);

    /// Makes a socket pair: [0] for this process (close-on-exec), [1] for the child, also
    /// close-on-exec; the child's start clears that flag on its own copy (KeepAcrossExec). Returns
    /// false on failure.
    static bool MakePair(int fds[2]);
    /// Called between fork and exec in the child: keeps `descriptor` open across exec. Async-signal-safe.
    static void KeepAcrossExec(int descriptor);
    /// Reads JINX_MENU_FD, removes it from the environment (so later children do not see it) and
    /// returns the descriptor, or -1.
    static int TakeFromEnvironment();

    static QByteArray Encode(const QStringList& fields);
    static QStringList Decode(const QByteArray& line);

signals:
    void Received(const QStringList& fields);
    /// The other end closed (its process ended). Emitted once.
    void Closed();

private:
    void OnReadable();
    void Close();

    int fd = -1;
    QSocketNotifier* notifier = nullptr;
    QByteArray buffer;
};

} // namespace QtCommon
