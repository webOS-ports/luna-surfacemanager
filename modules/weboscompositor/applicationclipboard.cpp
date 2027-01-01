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

#include "applicationclipboard.h"

#include <QDebug>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#include <wayland-client.h>

namespace
{
// By all the names applications ask for it
constexpr const char *kTypes[] = { "text/plain;charset=utf-8", "text/plain", "UTF8_STRING" };

ApplicationClipboard *of(void *data) { return static_cast<ApplicationClipboard *>(data); }

const wl_registry_listener kRegistry = {
    [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) { of(data)->global(registry, name, interface); },
    [](void *, wl_registry *, uint32_t) {},
};
const wl_data_source_listener kSource = {
    [](void *, wl_data_source *, const char *) {},
    [](void *data, wl_data_source *, const char *, int32_t fd) { of(data)->send(fd); },
    [](void *data, wl_data_source *source) { of(data)->cancelled(source); },
    [](void *, wl_data_source *) {},
    [](void *, wl_data_source *) {},
    [](void *, wl_data_source *, uint32_t) {},
};
} // namespace

ApplicationClipboard::ApplicationClipboard(int fd, QObject *parent) : QObject(parent)
{
    m_display = wl_display_connect_to_fd(fd);
    if (!m_display)
        return;
    m_registry = wl_display_get_registry(m_display);
    wl_registry_add_listener(m_registry, &kRegistry, this);
    m_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &ApplicationClipboard::read);
    flush();
}

ApplicationClipboard::~ApplicationClipboard()
{
    for (const Sending &sending : std::as_const(m_sending)) {
        delete sending.notifier;
        ::close(sending.fd);
    }
    delete m_notifier;
    // Only freed here, nothing is sent: disconnecting leaves them behind
    if (m_source)
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(m_source));
    if (m_device)
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(m_device));
    if (m_manager)
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(m_manager));
    if (m_seat)
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(m_seat));
    if (m_registry)
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(m_registry));
    if (m_display)
        wl_display_disconnect(m_display);
}

/*
 * LuneOS's libwayland-client leaves the process with _exit() when its
 * connection breaks (meta-luneos, wayland: "client: Exit on a fatal connection
 * error"), which is meant for an application and here would be the compositor
 * itself. So it is never let find that out: the socket is asked first, and
 * once the other end has gone nothing of libwayland's reads or writes again.
 * The other end is this thread's too, so it cannot go in between.
 */
bool ApplicationClipboard::connected()
{
    if (lost())
        return false;
    pollfd ends = { wl_display_get_fd(m_display), POLLIN | POLLRDHUP, 0 };
    if (poll(&ends, 1, 0) > 0 && (ends.revents & (POLLHUP | POLLRDHUP | POLLERR | POLLNVAL))) {
        qWarning("ApplicationClipboard: lost the compositor");
        m_lost = true;
        if (m_notifier)
            m_notifier->setEnabled(false);
        return false;
    }
    return true;
}

void ApplicationClipboard::flush()
{
    if (!connected())
        return;
    if (wl_display_flush(m_display) < 0 && errno != EAGAIN) {
        qWarning("ApplicationClipboard: lost the compositor: %s", strerror(errno));
        m_lost = true;
    }
}

void ApplicationClipboard::read()
{
    if (!connected())
        return;
    // Not wl_display_dispatch(), which would wait when there is nothing
    while (wl_display_prepare_read(m_display) != 0)
        wl_display_dispatch_pending(m_display);
    if (wl_display_read_events(m_display) < 0 || wl_display_dispatch_pending(m_display) < 0)
    {
        qWarning("ApplicationClipboard: lost the compositor: %s", strerror(errno));
        m_notifier->setEnabled(false);
        m_lost = true;
        return;
    }
    flush();
}

void ApplicationClipboard::global(wl_registry *registry, uint32_t name, const char *interface)
{
    if (!m_seat && !strcmp(interface, wl_seat_interface.name))
        m_seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
    else if (!m_manager && !strcmp(interface, wl_data_device_manager_interface.name))
        m_manager = static_cast<wl_data_device_manager *>(
            wl_registry_bind(registry, name, &wl_data_device_manager_interface, 1));
    if (m_seat && m_manager && !m_device)
    {
        m_device = wl_data_device_manager_get_data_device(m_manager, m_seat);
        if (m_waiting)
            offer();
    }
}

void ApplicationClipboard::copy(const QByteArray &utf8)
{
    if (utf8.isEmpty() || !connected())
        return;
    m_text    = utf8;
    m_waiting = !m_device;
    if (m_device)
        offer();
    flush();
}

void ApplicationClipboard::offer()
{
    m_waiting = false;
    // The one before is destroyed when the compositor cancels it
    m_source = wl_data_device_manager_create_data_source(m_manager);
    wl_data_source_add_listener(m_source, &kSource, this);
    for (const char *type : kTypes)
        wl_data_source_offer(m_source, type);
    wl_data_device_set_selection(m_device, m_source, 0);
}

namespace
{
// An application may have closed its end by now, which is not to end the shell
ssize_t writeWithoutSigpipe(int fd, const char *data, size_t size)
{
    sigset_t pipe, before, pending;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    sigpending(&pending);
    pthread_sigmask(SIG_BLOCK, &pipe, &before);
    const ssize_t written = write(fd, data, size);
    const int error = errno;
    if (written < 0 && error == EPIPE && !sigismember(&pending, SIGPIPE)) {
        const timespec now = {};
        sigtimedwait(&pipe, nullptr, &now);
    }
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    errno = error;
    return written;
}
} // namespace

void ApplicationClipboard::send(int fd)
{
    // It may be this thread that reads it, the compositor keeping a copy: a
    // pipe takes 64 KB, and the rest is not to be waited for here
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);

    Sending sending;
    sending.fd = fd;
    sending.text = m_text;
    if (!writeOn(sending)) {
        ::close(fd);
        return;
    }

    sending.notifier = new QSocketNotifier(fd, QSocketNotifier::Write, this);
    connect(sending.notifier, &QSocketNotifier::activated, this, [this, fd] {
        for (Sending &one : m_sending) {
            if (one.fd == fd) {
                if (!writeOn(one))
                    finish(fd);
                return;
            }
        }
    });
    m_sending.append(sending);
}

bool ApplicationClipboard::writeOn(Sending &sending)
{
    while (sending.written < sending.text.size()) {
        const ssize_t written = writeWithoutSigpipe(sending.fd, sending.text.constData() + sending.written,
                                                    size_t(sending.text.size() - sending.written));
        if (written < 0 && errno == EINTR)
            continue;
        if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return true;
        if (written <= 0) {
            // EPIPE is an application that asked and then went away
            if (errno != EPIPE)
                qWarning("ApplicationClipboard: not all of the text was taken: %s", strerror(errno));
            return false;
        }
        sending.written += written;
    }
    return false;
}

void ApplicationClipboard::finish(int fd)
{
    for (qsizetype i = 0; i < m_sending.size(); ++i) {
        if (m_sending.at(i).fd != fd)
            continue;
        // From its own signal
        m_sending.at(i).notifier->setEnabled(false);
        m_sending.at(i).notifier->deleteLater();
        ::close(fd);
        m_sending.removeAt(i);
        return;
    }
}

void ApplicationClipboard::cancelled(wl_data_source *source)
{
    wl_data_source_destroy(source);
    if (source == m_source)
        m_source = nullptr;
}
