// Copyright (c) 2013-2022 LG Electronics, Inc.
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

#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandSurface>
#include <QWaylandQuickItem>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>
#include <QDebug>
#include <QRect>

#include "waylandtextmodel.h"
#include "waylandtextmodelfactory.h"
#include "waylandinputmethodcontext.h"

#include "webossurfaceitem.h"

const struct text_model_interface WaylandTextModel::textModelImplementation = {
    WaylandTextModel::textModelSetSurroundingText,
    WaylandTextModel::textModelActivate,
    WaylandTextModel::textModelDeactivate,
    WaylandTextModel::textModelReset,
    WaylandTextModel::textModelSetCursorRectangle,
    WaylandTextModel::textModelSetContentType,
    WaylandTextModel::textModelInvokeAction,
    WaylandTextModel::textModelCommit,
    WaylandTextModel::textModelShowInputPanel,
    WaylandTextModel::textModelHideInputPanel,
    WaylandTextModel::textModelSetMaxTextLength,
    WaylandTextModel::textModelSetPlatformData,
    WaylandTextModel::textModelSetEnterKeyType,
    WaylandTextModel::textModelSetInputPanelRect,
    WaylandTextModel::textModelResetInputPanelRect,
};

WaylandTextModel::WaylandTextModel(WaylandTextModelFactory *factory, struct wl_client *client, struct wl_resource *resource, uint32_t id)
    : m_inputMethod(nullptr)
    , m_context(0)
    , m_surface(0)
    , m_active(false)
    , m_factory(factory)
    , m_delegate(new WaylandTextModelDelegate())
{
    qDebug() << this << client << resource;
    m_resource = wl_client_add_object(client, &text_model_interface, &textModelImplementation, id, this);
    m_resource->destroy = WaylandTextModel::destroyTextModel;
    wl_signal_init(&m_resource->destroy_signal);
}

WaylandTextModel::~WaylandTextModel()
{
    qDebug() << m_resource << this;
    m_resource = NULL;
}

void WaylandTextModel::commitString(uint32_t serial, const char *text)
{
    qDebug() << QString(text);
    m_delegate->commitString(m_resource, serial, text);
}

void WaylandTextModel::preEditString(uint32_t serial, const char *text, const char* commit)
{
    qDebug() << QString(text) << QString(commit);
    m_delegate->preEditString(m_resource, serial, text, commit);
}

void WaylandTextModel::preEditStyling(uint32_t serial, uint32_t index, uint32_t length, uint32_t style)
{
    m_delegate->preEditStyling(m_resource, serial, index, length, style);
}

void WaylandTextModel::preEditCursor(uint32_t serial, int32_t index)
{
    m_delegate->preEditCursor(m_resource, serial, index);
}

void WaylandTextModel::deleteSurroundingText(uint32_t serial, int32_t index, uint32_t length)
{
    qDebug() << index << length;
    m_delegate->deleteSurroundingText(m_resource, serial, index, length);
}

void WaylandTextModel::cursorPosition(uint32_t serial, int32_t index, int32_t anchor)
{
    m_delegate->cursorPosition(m_resource, serial, index, anchor);
}

void WaylandTextModel::modifiersMap(struct wl_array *map)
{
    m_delegate->modifiersMap(m_resource, map);
}

void WaylandTextModel::keySym(uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers)
{
    m_delegate->keySym(m_resource, serial, time, sym, state, modifiers);
}

void WaylandTextModel::sendEntered()
{
    m_delegate->sendEntered(m_resource, m_surface);
}

void WaylandTextModel::sendLeft()
{
    m_active = false;
    m_delegate->sendLeft(m_resource);
}

namespace {
//! The text models waiting to resume. Each forgets its place when it goes.
QList<QPointer<WaylandTextModel>> &suspendedModels()
{
    static QList<QPointer<WaylandTextModel>> models;
    return models;
}
}

void WaylandTextModel::claimResume(bool suspended)
{
    QList<QPointer<WaylandTextModel>> &s_suspendedModels = suspendedModels();
    for (const QPointer<WaylandTextModel> &other : std::as_const(s_suspendedModels)) {
        // Only this surface's: another's cannot compete, as a field resumes
        // only while its own surface has the focus. Its client was not told
        // that the field is off and would not ask for it again. A field held
        // for want of an input method has none to compare, and will have this
        // one.
        if (other && other != this && other->m_focusSurface == m_focusSurface
                && (!m_inputMethod || !other->m_inputMethod || other->m_inputMethod == m_inputMethod))
            other->m_suspended = false;
    }
    s_suspendedModels.removeIf([](const QPointer<WaylandTextModel> &model) {
        return !model || !model->m_suspended;
    });

    m_suspended = suspended;
    if (suspended && !s_suspendedModels.contains(this))
        s_suspendedModels.append(this);
}

void WaylandTextModel::inputMethodArrived()
{
    // Queued, and from a copy: resuming changes the list
    const QList<QPointer<WaylandTextModel>> waiting = suspendedModels();
    qInfo() << "an input method has come," << waiting.size() << "fields waiting";
    for (const QPointer<WaylandTextModel> &model : waiting) {
        if (model)
            QMetaObject::invokeMethod(model.data(), [m = model.data()] { m->resumeIfFocused(); }, Qt::QueuedConnection);
    }
}

void WaylandTextModel::suspend()
{
    // Ends the input method's context without telling the client: see the header.
    if (m_inputMethod)
        m_inputMethod->suspend();
    m_active = false;
    claimResume(true);
}

bool WaylandTextModel::activateWithoutSurface(WaylandInputMethod *method)
{
    setInputMethod(method, nullptr);
    if (!isAllowed() || m_active)
        return false;

    // No claimResume(): the application's field that was suspended for this one
    // is to come back when its surface has the focus again.
    m_active = true;
    emit activated();
    return true;
}

void WaylandTextModel::deactivateWithoutSurface()
{
    if (!m_active)
        return;
    m_active = false;
    emit deactivated();
}

void WaylandTextModel::describeField(uint32_t hint, uint32_t purpose, uint32_t enterKeyType)
{
    m_fieldState.hasContentType = true;
    m_fieldState.hint = hint;
    m_fieldState.purpose = purpose;
    m_fieldState.hasEnterKeyType = true;
    m_fieldState.enterKeyType = enterKeyType;
    emit contentTypeChanged(hint, purpose);
    emit enterKeyTypeChanged(enterKeyType);
}

void WaylandTextModel::setSurroundingText(const QString &text, uint32_t cursor, uint32_t anchor)
{
    m_fieldState.hasSurroundingText = true;
    m_fieldState.surroundingText = text;
    m_fieldState.cursor = cursor;
    m_fieldState.anchor = anchor;
    emit surroundingTextChanged(text, cursor, anchor);
}

void WaylandTextModel::requestPanel(bool shown)
{
    m_fieldState.panelRequested = shown;
    if (!isActive())
        return;
    if (shown)
        emit showInputPanel();
    else
        emit hideInputPanel();
}

void WaylandTextModel::watchFocus(QWaylandSurface *surface)
{
    m_focusSurface = surface;

    // We are interested in when the surface gets unfocused, and focused again.
    if (m_surfaceItem)
        connect(m_surfaceItem.data(), &QQuickItem::activeFocusChanged,
                this, &WaylandTextModel::handleActiveFocusChanged, Qt::UniqueConnection);

    QWaylandSeat *seat = m_inputMethod ? m_inputMethod->inputDevice() : nullptr;
    if (seat == m_seat)
        return;
    if (m_seat)
        disconnect(m_seat.data(), &QWaylandSeat::keyboardFocusChanged,
                   this, &WaylandTextModel::handleKeyboardFocusChanged);
    m_seat = seat;
    if (m_seat)
        connect(m_seat.data(), &QWaylandSeat::keyboardFocusChanged,
                this, &WaylandTextModel::handleKeyboardFocusChanged, Qt::UniqueConnection);
}

bool WaylandTextModel::surfaceHasFocus() const
{
    if (!m_focusSurface || !m_surfaceItem || !m_inputMethod)
        return false;

    const QWaylandSeat *seat = m_inputMethod->inputDevice();
    return seat && seat->keyboardFocus() == m_focusSurface && m_surfaceItem->hasActiveFocus();
}

void WaylandTextModel::resumeIfFocused()
{
    // Read once: the signals setInputMethod() emits run other code.
    WebOSSurfaceItem *item = m_surfaceItem.data();
    if (!m_suspended || m_active || !m_focusSurface || !item)
        return;

    // The input method may have gone and come back while this was suspended:
    // look it up again, as an activation does.
    WaylandInputMethod *method = m_factory ? m_factory->findInputMethod(item->displayId())
                                           : m_inputMethod.data();
    if (!method)
        return;
    setInputMethod(method, item);
    // Its seat too, which a field held for want of an input method has not
    watchFocus(m_focusSurface);

    if (!method->allowed() || !surfaceHasFocus())
        return;

    const QWaylandSurface *surface = m_focusSurface.data();
    qInfo() << this << "resumes on" << surface << "- its surface has the keyboard again";
    m_surface = surface->resource();
    claimResume(false);
    m_active = true;
    emit resumed();
}

void WaylandTextModel::sendInputPanelState(const WaylandInputPanel::InputPanelState state) const
{
    m_delegate->sendInputPanelState(m_resource, state);
}

void WaylandTextModel::sendInputPanelRect(const QRect& geometry) const
{
    m_delegate->sendInputPanelRect(m_resource, geometry.x(), geometry.y(), geometry.width(), geometry.height());
}

void WaylandTextModel::textModelSetSurroundingText(struct wl_client *client, struct wl_resource *resource, const char *text, uint32_t cursor, uint32_t anchor)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_fieldState.hasSurroundingText = true;
    that->m_fieldState.surroundingText = QString::fromUtf8(text);
    that->m_fieldState.cursor = cursor;
    that->m_fieldState.anchor = anchor;
    emit that->surroundingTextChanged(QString(text), cursor, anchor);

}

WebOSSurfaceItem *WaylandTextModel::surfaceItem() const
{
    return m_surfaceItem.data();
}

void WaylandTextModel::setInputMethod(WaylandInputMethod *method, WebOSSurfaceItem *item)
{
    Q_ASSERT(method);

    // NOTE: m_inputMethod goes to NULL as a QPointer, when only IME Server is down.
    // In that case, context is also destroyed. So we can create new context without worrying memory leak.
    if (!m_inputMethod)
        new WaylandInputMethodContext(method, this); // context has a lifecycle which is bound to wayland resource

    m_inputMethod = method;
    m_surfaceItem = item;

    m_inputMethod->setTargetSurfaceItem(item);
    // Check m_preferredPanelRect as it can be set before.
    // Otherwise make sure preferredPanelRect reset.
    if (m_preferredPanelRect.isNull())
        m_inputMethod->resetPreferredPanelRect();
    else
        m_inputMethod->setPreferredPanelRect(m_preferredPanelRect);
}

void WaylandTextModel::textModelActivate(struct wl_client *client, struct wl_resource *resource, uint32_t serial, struct wl_resource *seat, struct wl_resource *surface)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    QWaylandSurface *surfaceRequested = QWaylandSurface::fromResource(surface);
    QWaylandQuickSurface *qs = static_cast<QWaylandQuickSurface *>(surfaceRequested);
    WebOSSurfaceItem* wsi = WebOSSurfaceItem::getSurfaceItemFromSurface(qs);

    if (!wsi) {
        qWarning() << "Unexpected:" << that << surfaceRequested << "has no WebOSSurfaceItem";
        return;
    }

    qDebug() << "activation request for" << surfaceRequested << wsi;

    WaylandInputMethod *method = that->factory()->findInputMethod(wsi->displayId());
    if (!method) {
        /*
         * Not dropped: kept until there is one. The input method is a client
         * that comes after boot and goes with every restart of the keyboard,
         * and an application does not ask a second time: the first field of
         * First Use showed a caret and took no keyboard until it was tapped
         * once more.
         *
         * Held as an activation for a surface without the keyboard is, below,
         * but the client is not told that the field is off: a Qt application
         * answers that by ending the field and destroying this, and there
         * would be nothing left to bring back (First Use on a Pixel 6a).
         */
        qWarning() << "No input method found for display" << wsi->displayId()
                   << "- held until there is one";
        that->m_active = false;
        that->m_surface = surface;
        that->m_surfaceItem = wsi;
        that->watchFocus(surfaceRequested);
        that->claimResume(true);
        return;
    }

    // Whenever activating text model, update input method
    that->setInputMethod(method, wsi);

    if (!that->isAllowed()) {
        qWarning() << "activation declined as IME is not allowed at the moment";
        return;
    }

    if (!that->m_inputMethod->inputDevice()) {
        qWarning() << "No input device allocated for input method" << that->m_inputMethod;
        return;
    }

    QWaylandSurface *surfaceFocused = that->m_inputMethod->inputDevice()->keyboardFocus();
    if (surfaceFocused != surfaceRequested) {
        /*
         * Not dropped: kept until the surface has the keyboard. An application
         * opened from a notification focuses its field while its card is still
         * on the way in, before the shell hands the card the keyboard, and it
         * does not ask a second time. The field then showed a caret that took
         * no input method, until it was tapped.
         */
        qWarning() << "activation declined for non-focused surface:" << surfaceRequested
                   << "focused:" << surfaceFocused << "- held until it has the keyboard";
        that->sendLeft();
        that->m_surface = surface;
        that->watchFocus(surfaceRequested);
        that->claimResume(true);
        return;
    }

    if (!that->isActive()) {
        that->m_surface = surface;
        that->m_active = true;
        that->watchFocus(surfaceRequested);
        that->claimResume(false);

        emit that->activated();
    } else {
        qDebug() << that << "already active for" << surfaceRequested;
    }
}

void WaylandTextModel::textModelDeactivate(struct wl_client *client, struct wl_resource *resource, struct wl_resource *seat)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (that->isActive()) {
        that->m_active = false;
        emit that->deactivated();
    }

    if (that->handle())
        wl_resource_destroy(that->handle());
}

void WaylandTextModel::textModelReset(struct wl_client *client, struct wl_resource *resource, uint32_t serial)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (that->isActive()) {
        emit that->reset(serial);
    }
}

void WaylandTextModel::textModelSetCursorRectangle(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height)
{
    Q_UNUSED(client);

    /*
     * Kept rather than dropped: it is the one thing that says where in a client
     * the field being typed into is. The shell's edit overlay offers Cut, Copy
     * and Paste only for a press on that field, not for one anywhere else in
     * the application while some field happens to hold the focus.
     *
     * A caret is often a line with no width, so a zero width is a real caret;
     * only a negative size is nonsense.
     */
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (width < 0 || height < 0)
        return;

    const QRect rect(x, y, width, height);
    if (that->m_hasCursorRectangle && that->m_cursorRectangle == rect)
        return;

    that->m_cursorRectangle = rect;
    that->m_hasCursorRectangle = true;
    qDebug() << that << "cursor rectangle" << rect;
    emit that->cursorRectangleChanged();
}

void WaylandTextModel::textModelSetContentType(struct wl_client *client, struct wl_resource *resource, uint32_t hint, uint32_t purpose)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_fieldState.hasContentType = true;
    that->m_fieldState.hint = hint;
    that->m_fieldState.purpose = purpose;
    emit that->contentTypeChanged(hint, purpose);
}

void WaylandTextModel::textModelSetEnterKeyType(struct wl_client *client, struct wl_resource *resource, uint32_t enter_key_type)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_fieldState.hasEnterKeyType = true;
    that->m_fieldState.enterKeyType = enter_key_type;
    emit that->enterKeyTypeChanged(enter_key_type);
}

void WaylandTextModel::textModelInvokeAction(struct wl_client *client, struct wl_resource *resource, uint32_t button, uint32_t index)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (that->isActive()) {
        emit that->actionInvoked(button, index);
    }
}

void WaylandTextModel::textModelCommit(struct wl_client *client, struct wl_resource *resource)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (that->isActive()) {
        emit that->commit();
    }
}

void WaylandTextModel::textModelSetMaxTextLength(struct wl_client *client, struct wl_resource *resource, uint32_t length)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_fieldState.hasMaxTextLength = true;
    that->m_fieldState.maxTextLength = length;
    emit that->maxTextLengthChanged(length);
}

void WaylandTextModel::textModelSetPlatformData(struct wl_client *client, struct wl_resource *resource, const char *text)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    emit that->platformDataChanged(QString(text));
}

void WaylandTextModel::textModelShowInputPanel(struct wl_client *client, struct wl_resource *resource)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    // Kept also while not active, for the activation that resumes.
    that->m_fieldState.panelRequested = true;
    if (that->isActive()) {
        emit that->showInputPanel();
    }
}

void WaylandTextModel::textModelHideInputPanel(struct wl_client *client, struct wl_resource *resource)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->hidePanel();
}

void WaylandTextModel::hidePanel()
{
    m_fieldState.panelRequested = false;
    if (isActive())
        emit hideInputPanel();
}

void WaylandTextModel::textModelSetInputPanelRect(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, uint32_t width, uint32_t height)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_preferredPanelRect = QRect(x, y, width, height);
    if (that->m_inputMethod && that->m_inputMethod->isActiveModel(that))
        that->m_inputMethod->setPreferredPanelRect(that->m_preferredPanelRect);
    qDebug() << "Client request InputPanelRect:" << that->m_preferredPanelRect;
}

void WaylandTextModel::textModelResetInputPanelRect(struct wl_client *client, struct wl_resource *resource)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    that->m_preferredPanelRect = QRect();
    if (that->m_inputMethod && that->m_inputMethod->isActiveModel(that))
        that->m_inputMethod->resetPreferredPanelRect();
}

void WaylandTextModel::destroyTextModel(struct wl_resource *resource)
{
    WaylandTextModel* that = static_cast<WaylandTextModel*>(resource->data);
    if (that->m_inputMethod && that->m_inputMethod->isActiveModel(that))
        that->m_inputMethod->resetPreferredPanelRect();
    that->m_active = false;
    emit that->destroyed();
    delete that;
}

void WaylandTextModel::handleActiveFocusChanged()
{
    QWaylandQuickItem *item = qobject_cast<QWaylandQuickItem *>(sender());
    if (!item)
        return;

    if (!item->hasActiveFocus()) {
        if (m_active && m_inputMethod && m_inputMethod->isActiveModel(this)) {
            qWarning() << "deactivate the current context as the surface item initiated it gets unfocused" << item;
            suspend();
        }
        return;
    }

    // Queued: the item's focusInEvent() gives its surface the seat's keyboard,
    // and resuming needs that done. Posted to this, so it is dropped with it.
    if (m_suspended)
        QMetaObject::invokeMethod(this, [this] { resumeIfFocused(); }, Qt::QueuedConnection);
}

/*
 * The seat's keyboard coming back to the surface can be what completes its
 * focus: an activation the client asked for while the keyboard was elsewhere
 * is held until then.
 *
 * Its going elsewhere ends nothing. A touch on another surface - an
 * application's dashboard, say - moves the seat's keyboard there and leaves
 * the Qt focus, and with it the keys, where it was: the input method's grab
 * goes on taking them and typing them into this field, as it always has. Ended
 * here, those keys would be dropped instead, the field's item having the Qt
 * focus but no longer the keyboard.
 */
void WaylandTextModel::handleKeyboardFocusChanged(QWaylandSurface *newFocus, QWaylandSurface *oldFocus)
{
    Q_UNUSED(oldFocus);

    if (m_suspended && m_focusSurface && newFocus == m_focusSurface)
        QMetaObject::invokeMethod(this, [this] { resumeIfFocused(); }, Qt::QueuedConnection);
}

void WaylandTextModel::setDelegate(WaylandTextModelDelegate *delegate)
{
    m_delegate.reset(delegate);
}

void WaylandTextModelDelegate::commitString(wl_resource* resource, uint32_t serial, const char *text)
{
    text_model_send_commit_string(resource, serial, text);
}

void WaylandTextModelDelegate::preEditString(wl_resource *resource, uint32_t serial, const char *text, const char* commit)
{
    text_model_send_preedit_string(resource, serial, text, commit);
}

void WaylandTextModelDelegate::preEditStyling(wl_resource *resource, uint32_t serial, uint32_t index, uint32_t length, uint32_t style)
{
    text_model_send_preedit_styling(resource, serial, index, length, style);
}

void WaylandTextModelDelegate::preEditCursor(wl_resource *resource, uint32_t serial, int32_t index)
{
    text_model_send_preedit_cursor(resource, serial, index);
}

void WaylandTextModelDelegate::deleteSurroundingText(wl_resource *resource, uint32_t serial, int32_t index, uint32_t length)
{
    text_model_send_delete_surrounding_text(resource, serial, index, length);
}

void WaylandTextModelDelegate::cursorPosition(wl_resource *resource, uint32_t serial, int32_t index, int32_t anchor)
{
    text_model_send_cursor_position(resource, serial, index, anchor);
}

void WaylandTextModelDelegate::modifiersMap(wl_resource *resource, struct wl_array *map)
{
    text_model_send_modifiers_map(resource, map);
}

void WaylandTextModelDelegate::keySym(wl_resource *resource, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers)
{
    text_model_send_keysym(resource, serial, time, sym, state, modifiers);
}

void WaylandTextModelDelegate::sendEntered(wl_resource* resource, wl_resource* surface)
{
    text_model_send_enter(resource, surface);
}

void WaylandTextModelDelegate::sendLeft(wl_resource* resource)
{
    text_model_send_leave(resource);
}

void WaylandTextModelDelegate::sendInputPanelState(wl_resource* resource, uint32_t state)
{
    text_model_send_input_panel_state(resource, state);
}

void WaylandTextModelDelegate::sendInputPanelRect(wl_resource* resource, int32_t x, int32_t y,
                                                  uint32_t width, uint32_t height)
{
    text_model_send_input_panel_rect(resource, x, y, width, height);
}
