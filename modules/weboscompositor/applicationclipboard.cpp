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
    delete m_notifier;
    if (m_display)
        wl_display_disconnect(m_display);
}

void ApplicationClipboard::flush()
{
    if (wl_display_flush(m_display) < 0 && errno != EAGAIN)
        qWarning("ApplicationClipboard: %s", strerror(errno));
}

void ApplicationClipboard::read()
{
    // Not wl_display_dispatch(), which would wait when there is nothing
    while (wl_display_prepare_read(m_display) != 0)
        wl_display_dispatch_pending(m_display);
    if (wl_display_read_events(m_display) < 0 || wl_display_dispatch_pending(m_display) < 0)
    {
        qWarning("ApplicationClipboard: lost the compositor: %s", strerror(errno));
        m_notifier->setEnabled(false);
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
    if (!m_display || utf8.isEmpty())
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

void ApplicationClipboard::send(int fd) const
{
    // It may be this thread that reads it: a pipe takes 64 KB, and more than
    // that is not to be waited for
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    // An application may have closed its end by now, which is not to end the shell
    sigset_t pipe, before, pending;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    sigpending(&pending);
    pthread_sigmask(SIG_BLOCK, &pipe, &before);
    const ssize_t written = write(fd, m_text.constData(), size_t(m_text.size()));
    if (written < 0 && errno == EPIPE && !sigismember(&pending, SIGPIPE)) {
        const timespec now = {};
        sigtimedwait(&pipe, nullptr, &now);
    }
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    if (written < m_text.size())
        qWarning("ApplicationClipboard: not all of the text was taken");
    close(fd);
}

void ApplicationClipboard::cancelled(wl_data_source *source)
{
    wl_data_source_destroy(source);
    if (source == m_source)
        m_source = nullptr;
}
