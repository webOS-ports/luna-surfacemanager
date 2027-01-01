// Copyright (c) 2026 Alan Morford <alan-morford@users.noreply.github.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

#ifndef APPLICATIONCLIPBOARD_H
#define APPLICATIONCLIPBOARD_H

#include <QByteArray>
#include <QList>
#include <QSocketNotifier>

struct wl_display;
struct wl_registry;
struct wl_seat;
struct wl_data_device_manager;
struct wl_data_device;
struct wl_data_source;

/*!
 * Text from the shell on the applications' clipboard.
 *
 * The shell's own QClipboard is not theirs, and
 * QWaylandCompositor::overrideSelection() offers what it is given only to the
 * client that has the keyboard at that time. So this copies as an application
 * does: as a Wayland client, of the compositor in its own process. Nothing here
 * waits for the other side, which is the same thread.
 */
class ApplicationClipboard : public QObject
{
    Q_OBJECT
public:
    //! \a fd is a connection the compositor has made a client of. Closes it.
    explicit ApplicationClipboard(int fd, QObject *parent = nullptr);
    ~ApplicationClipboard() override;

    void copy(const QByteArray &utf8);

    //! Whether the connection has gone, and with it any use of this: the
    //! compositor ended it, or never took it. Make another.
    bool lost() const { return !m_display || m_lost; }

    // Of the Wayland listeners
    void global(wl_registry *registry, uint32_t name, const char *interface);
    //! Writes the text to \a fd and closes it. What a pipe does not take at
    //! once follows as it is read.
    void send(int fd);
    void cancelled(wl_data_source *source);

private:
    //! Text on its way to somebody who pastes it
    struct Sending {
        int fd = -1;
        QByteArray text;
        qsizetype written = 0;
        QSocketNotifier *notifier = nullptr;
    };

    void read();
    void offer();
    void flush();
    //! Asked before anything of libwayland's that reads or writes: see there
    bool connected();
    //! Whether there is more to write later
    bool writeOn(Sending &sending);
    void finish(int fd);

    wl_display *m_display = nullptr;
    wl_registry *m_registry = nullptr;
    wl_seat *m_seat = nullptr;
    wl_data_device_manager *m_manager = nullptr;
    wl_data_device *m_device = nullptr;
    wl_data_source *m_source = nullptr;
    QSocketNotifier *m_notifier = nullptr;
    QByteArray m_text;
    QList<Sending> m_sending;
    bool m_waiting = false; // to be offered, once the globals are known
    bool m_lost = false;
};

#endif // APPLICATIONCLIPBOARD_H
