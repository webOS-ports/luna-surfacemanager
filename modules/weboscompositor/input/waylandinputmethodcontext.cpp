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

#include <QGuiApplication>
#include <qpa/qplatformnativeinterface.h>

#include <QList>
#include <QDebug>
#include <limits>

#include <QWaylandCompositor>
#include <QWaylandSurface>
#include <QWaylandQuickItem>
#include <QWaylandSeat>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>
#include "waylandinputmethodcontext.h"
#include "waylandinputmethod.h"
#include "waylandinputpanel.h"
#include "waylandtextmodel.h"
#include "webossurfaceitem.h"
#include "waylandinputmethodmanager.h"
#include "inputpanelrectfollower.h"

#ifdef MULTIINPUT_SUPPORT
#include "../weboscorecompositor.h"
#include "../webosinputdevice.h"
#include "../webosseat/webosseat.h"
#endif

const struct input_method_context_interface WaylandInputMethodContext::inputMethodContextImplementation = {
    WaylandInputMethodContext::destroy,
    WaylandInputMethodContext::commitString,
    WaylandInputMethodContext::preEditString,
    WaylandInputMethodContext::preEditStyling,
    WaylandInputMethodContext::preEditCursor,
    WaylandInputMethodContext::deleteSurroundingText,
    WaylandInputMethodContext::cursorPosition,
    WaylandInputMethodContext::modifiersMap,
    WaylandInputMethodContext::keySym,
    WaylandInputMethodContext::grabKeyboard,
    WaylandInputMethodContext::key,
    WaylandInputMethodContext::modifiers
};

WaylandInputMethodContext::WaylandInputMethodContext(WaylandInputMethod* inputMethod, WaylandTextModel* model)
    : m_inputMethod(inputMethod)
    , m_textModel(model)
    , m_resource(0)
    , m_grabResource(0)
    , m_grabbed(false)
    , m_activated(false)
    , m_resourceCount(0)
#ifdef MULTIINPUT_SUPPORT
    , m_compositor(static_cast<WebOSCoreCompositor *>(inputMethod->compositor()))
#endif
    , m_delegate(new WaylandInputMethodContextDelegate())
{
    qDebug() << this;

    m_panelRectFollower = new InputPanelRectFollower(
        [this](const QRect &rect) { return panelRectForClient(rect); },
        [this](const QRect &rect) {
            if (!m_textModel)
                return;
            qInfo() << "[inputPanel] sending rect" << rect << "to" << m_textModel->surfaceItem();
            m_textModel->sendInputPanelRect(rect);
        },
        this);

    connect(model, SIGNAL(activated()), this, SLOT(activateTextModel()));
    connect(model, SIGNAL(resumed()), this, SLOT(resumeTextModel()));
    connect(model, SIGNAL(deactivated()), this, SLOT(deactivateTextModel()));
    connect(model, SIGNAL(destroyed()), this, SLOT(destroyTextModel()));
    connect(model, SIGNAL(contentTypeChanged(uint32_t, uint32_t)),
            this, SLOT(updateContentType(uint32_t, uint32_t)));
    connect(model, SIGNAL(enterKeyTypeChanged(uint32_t)),
            this, SLOT(updateEnterKeyType(uint32_t)));
    connect(model, SIGNAL(surroundingTextChanged(const QString&, uint32_t, uint32_t)),
            this, SLOT(updateSurroundingText(const QString&, uint32_t, uint32_t)));
    connect(model, SIGNAL(reset(uint32_t)), this, SLOT(resetContext(uint32_t)));
    connect(model, SIGNAL(commit()), this, SLOT(commit()));
    connect(model, SIGNAL(showInputPanel()), this, SLOT(showInputPanel()));
    connect(model, SIGNAL(hideInputPanel()), this, SLOT(hideInputPanel()));
    connect(model, SIGNAL(actionInvoked(uint32_t, uint32_t)), this, SLOT(invokeAction(uint32_t, uint32_t)));
    connect(model, SIGNAL(maxTextLengthChanged(uint32_t)), this, SLOT(maxTextLengthTextModel(uint32_t)));
    connect(model, SIGNAL(platformDataChanged(const QString&)), this, SLOT(platformDataModel(const QString&)));

    connect(m_inputMethod->inputPanel(), &WaylandInputPanel::reportPanelState,
            this, &WaylandInputMethodContext::updatePanelState);
    connect(m_inputMethod->inputPanel(), &WaylandInputPanel::reportPanelRect,
            this, &WaylandInputMethodContext::updatePanelRect);

    // Forward the signals so that we can show and hide the input panel
    connect(this, SIGNAL(activated()), m_inputMethod, SLOT(contextActivated()));
    connect(this, SIGNAL(deactivated()), m_inputMethod, SLOT(contextDeactivated()));
    connect(this, SIGNAL(destroyed()), m_inputMethod, SLOT(contextDeactivated()));
}

void WaylandInputMethodContext::destroyInputMethodContext(struct wl_resource* resource)
{
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    WaylandTextModel* model = that->m_textModel;

    if (model && model->isActive()) {
        that->updatePanelState(WaylandInputPanel::InputPanelHidden);
        model->sendLeft();
    }

    // Case when deactivate() & destroy() is not called. ex) MaliitServer is shutdown.
    if (resource == that->m_resource)
        that->m_resource = 0;

    free(resource);
    that->m_resourceCount--;

    that->maybeDestroy();
}

void WaylandInputMethodContext::destroy(struct wl_client *client, struct wl_resource *resource)
{
    Q_UNUSED(client);
    wl_resource_destroy(resource);
}

void WaylandInputMethodContext::commitString(struct wl_client *client, struct wl_resource *resource, uint32_t serial, const char *text)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->commitString(serial, text);
}

void WaylandInputMethodContext::preEditString(struct wl_client *client, struct wl_resource *resource, uint32_t serial, const char *text, const char* commit)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->preEditString(serial, text, commit);
}

void WaylandInputMethodContext::preEditStyling(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t index, uint32_t length, uint32_t style)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->preEditStyling(serial, index, length, style);
}

void WaylandInputMethodContext::preEditCursor(struct wl_client *client, struct wl_resource *resource, uint32_t serial, int32_t index)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->preEditCursor(serial, index);
}

void WaylandInputMethodContext::deleteSurroundingText(struct wl_client *client, struct wl_resource *resource, uint32_t serial, int32_t index, uint32_t length)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->deleteSurroundingText(serial, index, length);
}

void WaylandInputMethodContext::cursorPosition(struct wl_client *client, struct wl_resource *resource, uint32_t serial, int32_t index, int32_t anchor)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->cursorPosition(serial, index, anchor);
}

void WaylandInputMethodContext::modifiersMap(struct wl_client *client, struct wl_resource *resource, struct wl_array *map)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    if (that->m_textModel)
        that->m_textModel->modifiersMap(map);
}

void WaylandInputMethodContext::keySym(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers)
{
    Q_UNUSED(client);
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);

    // The input method handing a key back, for the application to act on. Said
    // out loud because the other half of this - whether the application does
    // anything with it - is invisible from here, and a shortcut that never
    // arrives looks exactly like one that arrived and was ignored.
    qInfo("[inputMethod] keysym 0x%x state=%u modifiers=0x%x -> %s",
          sym, state, modifiers,
          that->m_textModel ? "sent to the text model" : "DROPPED, no text model");

    if (that->m_textModel)
        that->m_textModel->keySym(serial, time, sym, state, modifiers);
}


void WaylandInputMethodContext::grabKeyboard(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);

    if (!that->m_inputMethod || !that->m_inputMethod->inputDevice()) {
        qWarning() << "No input device for input method" << that->m_inputMethod;
        return;
    }

    auto keyboardDevice = QWaylandKeyboardPrivate::get(that->m_inputMethod->inputDevice()->keyboard());

    // NOTE: Currenlty, version number is hardcoded as '1'; if any better idea for the value, please replace it.
    that->m_grabResource = keyboardDevice->add(client, id, 1);

    that->grabKeyboardImpl();
}

void WaylandInputMethodContext::focused(QWaylandSurface* surface)
{
    Q_UNUSED(surface);
    Q_ASSERT(m_keyboard);
    if (m_grabResource)
        updateModifiers();
}

void WaylandInputMethodContext::key(uint32_t serial, uint32_t time, uint32_t key, uint32_t state)
{
    Q_ASSERT(m_keyboard);
    if (m_grabResource)
        m_keyboard->send_key(m_grabResource->handle, serial, time, key, state);
}

void WaylandInputMethodContext::modifiers(uint32_t serial, uint32_t mods_depressed, uint32_t mods_latched, uint32_t mods_locked, uint32_t group)
{
    Q_ASSERT(m_keyboard);
    if (m_grabResource)
        m_keyboard->send_modifiers(m_grabResource->handle, serial, mods_depressed, mods_latched, mods_locked, group);
}

void WaylandInputMethodContext::updateModifiers()
{
    Q_ASSERT(m_keyboard);
    if (m_grabResource) {
#if QT_CONFIG(xkbcommon)
        auto xkb_state = m_keyboard->xkbState();
        auto modsDepressed = xkb_state_serialize_mods(xkb_state, (xkb_state_component)XKB_STATE_MODS_DEPRESSED);
        auto modsLatched   = xkb_state_serialize_mods(xkb_state, (xkb_state_component)XKB_STATE_MODS_LATCHED);
        auto modsLocked    = xkb_state_serialize_mods(xkb_state, (xkb_state_component)XKB_STATE_MODS_LOCKED);
        auto group         = xkb_state_serialize_group(xkb_state, (xkb_state_component)XKB_STATE_EFFECTIVE);

        xkb_state_update_mask(xkb_state, modsDepressed, modsLatched, modsLocked, 0, 0, group);
        modifiers(m_inputMethod->compositor()->nextSerial(), modsDepressed, modsLatched, modsLocked, group);
#endif
    }
}

//! The keyboard whose focused surface key() and modifiers() deliver to.
WebOSKeyboard *WaylandInputMethodContext::focusKeyboard(WaylandInputMethodContext *that)
{
    if (!that || !that->m_inputMethod || !that->m_inputMethod->inputDevice())
        return nullptr;

    return static_cast<WebOSKeyboard *>(that->m_inputMethod->inputDevice()->keyboard());
}

/*! Handles input_method_context.key: a key the input method received through
 * its keyboard grab and chose not to consume, handed back to be delivered to
 * the application as an ordinary wl_keyboard.key.
 *
 * This used to do nothing, which left keysym() as the only way back and so
 * made every keyboard shortcut depend on the client implementing
 * text_model.keysym. Chromium does not act on a keysym that carries modifiers
 * - Ctrl+C arrives and produces no key event at all - so Ctrl, Alt and Meta
 * combinations reached no web application. A real key event needs no such
 * cooperation: it is the same event the client would have received had no
 * input method been running.
 *
 * \a key is a raw evdev code, as wl_keyboard.key carries it.
 */
void WaylandInputMethodContext::key(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t time, uint32_t key, uint32_t state)
{
    Q_UNUSED(client);
    Q_UNUSED(serial);
    Q_UNUSED(time);

    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    WebOSKeyboard *keyboard = focusKeyboard(that);

    if (!keyboard) {
        qWarning() << "input_method_context.key with no keyboard to deliver it to";
        return;
    }

    // Before the key, so the client has Ctrl down when the letter arrives.
    // Done here rather than relying on the input method having sent
    // input_method_context.modifiers first: the order of the two requests is
    // the input method's choice, and the state is ours to know anyway.
    keyboard->sendCurrentModifiersToFocus();

    // Back to X-style, the form sendKeyEventToFocus() and the rest of
    // QWaylandKeyboard's key API expect.
    keyboard->sendKeyEventToFocus(key + 8, state);
}

/*! Handles input_method_context.modifiers: the input method telling us the
 * modifier state to apply to the keys it hands back.
 *
 * Needed for the same reason key() is. WebOSKeyboard::updateModifierState()
 * sends modifiers to the grabber instead of the focused client, so while the
 * input method holds the grab the client believes no modifier is down, and the
 * key() above would deliver Ctrl+C as a bare 'c'.
 *
 * The arguments are deliberately not passed on. They are indexed by the
 * modifiers_map the input method declared - maliit's is Shift, Control, Alt,
 * Logo, NumLock, so Control arrives as 0x2 - whereas wl_keyboard.modifiers is
 * indexed by the keymap we gave the client, where 0x2 is Lock. Relaying the
 * number asserted CapsLock and no Control, and Ctrl+C typed a capital C. Our
 * own xkb state says the same thing in the units the client actually reads.
 */
void WaylandInputMethodContext::modifiers(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t mods_depressed, uint32_t mods_latched, uint32_t mods_locked, uint32_t group)
{
    Q_UNUSED(client);
    Q_UNUSED(serial);
    Q_UNUSED(mods_depressed);
    Q_UNUSED(mods_latched);
    Q_UNUSED(mods_locked);
    Q_UNUSED(group);

    WaylandInputMethodContext* that = static_cast<WaylandInputMethodContext*>(resource->data);
    WebOSKeyboard *keyboard = focusKeyboard(that);

    if (!keyboard)
        return;

    keyboard->sendCurrentModifiersToFocus();
}

WaylandInputMethodContext::~WaylandInputMethodContext()
{
}

void WaylandInputMethodContext::maybeDestroy()
{
    //WaylandInputMethodContext will be destroyed now or soon.
    //So release grab also.
    releaseGrab();

    /* WaylandInputMethodContext has same life cycle with WaylandTextModel.
       But it has to be alive until all resources are destroyed. */
    if (m_textModel || m_resourceCount)
        return;

    delete this;
}

void WaylandInputMethodContext::deactivate()
{
    qDebug() << "model" << m_textModel;
    if (m_textModel && m_textModel->isActive()) {
        cleanup();
        updatePanelState(WaylandInputPanel::InputPanelHidden);
        m_textModel->sendLeft();
    }
}

void WaylandInputMethodContext::suspend()
{
    if (m_textModel && m_textModel->isActive()) {
        cleanup();
        updatePanelState(WaylandInputPanel::InputPanelHidden);
    }
}

void WaylandInputMethodContext::updatePanelState(const WaylandInputPanel::InputPanelState state)
{
    if (state == WaylandInputPanel::InputPanelHidden)
        m_panelRectFollower->hide();

    if (!m_textModel)
        return;

    m_textModel->sendInputPanelState(state);
}

void WaylandInputMethodContext::updatePanelRect(const QRect& rect)
{
    if (!m_textModel)
        return;

    // The rectangle depends on where the client is, so the active client is
    // followed for as long as the panel is up: see InputPanelRectFollower.
    const WebOSSurfaceItem *client = m_textModel->isActive() ? m_textModel->surfaceItem() : nullptr;
    m_panelRectFollower->show(rect, client ? client->window() : nullptr);
}

/*
 * The panel's rectangle in the coordinates of the client it is sent to.
 *
 * WaylandInputPanel takes it from the panel surface's window mask, so it is
 * in the panel surface's coordinates, and it used to go out as it was. A
 * client takes it for its own: Qt hands it on as
 * QInputMethod::keyboardRectangle(), documented as window coordinates. The
 * two only agree where the panel and the client happen to start at the same
 * place on screen - on LuneOS both sit just under the status bar - and
 * anywhere else an application made room for the keyboard in the wrong place.
 *
 * Mapped through the scene: panel surface to panel item, panel item to client
 * item (whatever the shell has done to either, a card moved or scaled), client
 * item to client surface. Sent unchanged where either item is missing, as it
 * always was.
 */
QRect WaylandInputMethodContext::panelRectForClient(const QRect& rect) const
{
    WebOSSurfaceItem *panel = m_inputMethod ? m_inputMethod->inputPanel()->activeSurfaceItem() : nullptr;
    WebOSSurfaceItem *client = m_textModel ? m_textModel->surfaceItem() : nullptr;

    if (!panel || !client || !rect.isValid())
        return rect;

    const QRectF inPanelItem(panel->mapFromSurface(QPointF(rect.topLeft())),
                             panel->mapFromSurface(QPointF(rect.x() + rect.width(), rect.y() + rect.height())));
    const QRectF inClientItem = client->mapRectFromItem(panel, inPanelItem);
    const QPointF topLeft = client->mapToSurface(inClientItem.topLeft());
    const QPointF bottomRight = client->mapToSurface(inClientItem.bottomRight());

    const QRect mapped(qRound(topLeft.x()), qRound(topLeft.y()),
                       qRound(bottomRight.x() - topLeft.x()), qRound(bottomRight.y() - topLeft.y()));

    return mapped;
}

void WaylandInputMethodContext::activateTextModel()
{
    if (!m_inputMethod) {
        qWarning() << "No input method available";
        return;
    }

    qDebug() << "model" << m_textModel << m_inputMethod << m_inputMethod->handle();

    if (!m_inputMethod->inputMethodManager()->requestInputMethod()) {
        connect(m_inputMethod->inputMethodManager(), SIGNAL(inputMethodAvaliable()),
                this, SLOT(continueTextModelActivation()),
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));

        qWarning() << "No input panel available, try to start MaliitServer";
        return;
    }

    if (!m_inputMethod->handle()) {
        qWarning() << "No input method handle available";
        return;
    }

    if (m_inputMethod->active()) {
        qWarning() << "InputMethodContext is already activated. it will be deactivated.";
        m_inputMethod->deactivate();
    }

    m_resource = (wl_resource*)calloc(1, sizeof(wl_resource));
    if (!m_resource)
        return;
    m_resourceCount++;
    m_resource->destroy = WaylandInputMethodContext::destroyInputMethodContext;
    m_resource->object.id = 0;
    m_resource->object.interface = &input_method_context_interface;
    m_resource->object.implementation = (void (**)(void)) &inputMethodContextImplementation;
    m_resource->data = this;
    wl_signal_init(&m_resource->destroy_signal);

    static unsigned int serial = 0; //TODO
    if(serial == UINT_MAX) {
         qDebug() << "Cannot increase serial greater than " << UINT_MAX;
         serial = 0;
    }
    wl_client_add_resource(m_inputMethod->handle()->client, m_resource);
    input_method_send_activate(m_inputMethod->handle(), m_resource, serial++);

    m_activated = true;

    emit activated();
    if (m_textModel)
        m_textModel->sendEntered();

    if (m_replayPending)
        replayFieldState();
}

void WaylandInputMethodContext::resumeTextModel()
{
    m_replayPending = true;
    activateTextModel();
}

/*
 * A client says what its field is right after it activates it, and not again
 * until something changes. An activation the compositor resumes has no client
 * request behind it, so without this the input method would start on an empty
 * field of no particular kind: no auto-capital at the start of a sentence, and
 * the letters of a number field. The panel is asked for again only if the
 * client had asked for it.
 */
void WaylandInputMethodContext::replayFieldState()
{
    m_replayPending = false;
    if (!m_textModel || !m_resource)
        return;

    const WaylandTextModel::FieldState &state = m_textModel->fieldState();
    if (state.hasSurroundingText)
        updateSurroundingText(state.surroundingText, state.cursor, state.anchor);
    if (state.hasContentType)
        updateContentType(state.hint, state.purpose);
    if (state.hasEnterKeyType)
        updateEnterKeyType(state.enterKeyType);
    if (state.hasMaxTextLength)
        maxTextLengthTextModel(state.maxTextLength);
    commit();

    if (state.panelRequested)
        showInputPanel();
}

void WaylandInputMethodContext::continueTextModelActivation()
{
    disconnect(m_inputMethod->inputMethodManager(), SIGNAL(inputMethodAvaliable()),
        this, SLOT(continueTextModelActivation()));

    // The input method was not running when the field was activated, and what
    // the client said of its field since went to nobody: its kind, its text,
    // and that it wants the panel. It does not say any of it again, so the
    // first field after boot had a keyboard of no particular kind, or none.
    m_replayPending = true;
    activateTextModel();
}

void WaylandInputMethodContext::deactivateTextModel()
{
    WaylandTextModel* textModel = qobject_cast<WaylandTextModel*>(sender());
    qDebug() << "model" << textModel;
    cleanup();
    updatePanelState(WaylandInputPanel::InputPanelHidden);
    if (m_textModel)
        m_textModel->sendLeft();
}

void WaylandInputMethodContext::destroyTextModel()
{
    WaylandTextModel* textModel = qobject_cast<WaylandTextModel*>(sender());
    qDebug() << "model" << textModel;
    m_textModel = NULL;
    cleanup();

    maybeDestroy();
}

void WaylandInputMethodContext::updateContentType(uint32_t hint, uint32_t purpose)
{
    m_delegate->sendContentType(m_resource, hint, purpose);
}

void WaylandInputMethodContext::updateEnterKeyType(uint32_t enter_key_type)
{
    m_delegate->sendEnterKeyType(m_resource, enter_key_type);
}

void WaylandInputMethodContext::updateSurroundingText(const QString& text, uint32_t cursor, uint32_t anchor)
{
    m_delegate->sendSurroundingText(m_resource, text.toUtf8().data(), cursor, anchor);
}

void WaylandInputMethodContext::resetContext(uint32_t serial)
{
    m_delegate->sendReset(m_resource, serial);
}

void WaylandInputMethodContext::commit()
{
    m_delegate->sendCommit(m_resource);
}

void WaylandInputMethodContext::invokeAction(uint32_t button, uint32_t index)
{
    m_delegate->sendInvokeAction(m_resource, button, index);
}

void WaylandInputMethodContext::maxTextLengthTextModel(uint32_t length)
{
    m_delegate->sendMaxTextLength(m_resource, length);
}

void WaylandInputMethodContext::platformDataModel(const QString& text)
{
    if (m_resource) {
        input_method_context_send_platform_data(m_resource, text.toUtf8().data());
    }
}

void WaylandInputMethodContext::cleanup()
{
    m_panelRectFollower->hide();

    if (!m_inputMethod)
        return;

    disconnect(m_inputMethod->inputMethodManager(), SIGNAL(inputMethodAvaliable()),
        this, SLOT(continueTextModelActivation()));

    /* Prevent from sending deactivate repeatedly. Otherwise client can be stuck
       after reqeust to destroy input_method_context. */
    if (!m_activated)
        return;

    m_activated = false;
    if (m_resource && m_inputMethod->handle()) {
        input_method_send_deactivate(m_inputMethod->handle(), m_resource);
        emit deactivated();
        // It is supposed that the resource will be destroyed soon.
        // It is better to send nothing through the resource
        m_resource = 0;
    }
    releaseGrab();
}

void WaylandInputMethodContext::releaseGrab()
{
    releaseGrabImpl();
    m_grabResource = NULL;
}

void WaylandInputMethodContext::grabKeyboardImpl()
{
    // The keyboard is ours already, but this is a new wl_keyboard, with a new
    // xkb state on the other end: it starts out knowing of no modifier.
    if (m_grabbed) {
        updateModifiers();
        return;
    }

#ifdef MULTIINPUT_SUPPORT
    QList<QWaylandSeat *> devices = m_compositor->inputDevices();
    foreach (QWaylandSeat *device, devices) {
        auto p_keyboard = static_cast<WebOSKeyboard*>(device->keyboard());
        if (p_keyboard) {
            p_keyboard->startGrab(this);

            if(dynamic_cast<WebOSInputDevice*>(device) == nullptr) {
                continue;
            }

            int devId = static_cast<WebOSInputDevice*>(device)->id();
            m_compositor->inputManager()->setGrabStatus(devId, true);
        }
    }
#else
    if (!m_inputMethod || !m_inputMethod->inputDevice()) {
        qWarning() << "No input device for input method" << m_inputMethod;
        return;
    }
    m_grabKeyboard = static_cast<WebOSKeyboard*>(m_inputMethod->inputDevice()->keyboard());
    m_grabKeyboard->startGrab(this);
#endif

    m_grabbed = true;
}

void WaylandInputMethodContext::releaseGrabImpl()
{
    if (!m_grabbed)
        return;

#ifdef MULTIINPUT_SUPPORT
    QList<QWaylandSeat *> devices = m_compositor->inputDevices();
    foreach (QWaylandSeat *device, devices) {
        auto p_keyboard = static_cast<WebOSKeyboard*>(device->keyboard());
        if (p_keyboard && p_keyboard->currentGrab() == this) {
            p_keyboard->endGrab(this);

            if(dynamic_cast<WebOSInputDevice*>(device) == nullptr) {
                continue;
            }

            int devId = static_cast<WebOSInputDevice*>(device)->id();
            m_compositor->inputManager()->setGrabStatus(devId, false);
        }
    }
#else
    if (m_grabKeyboard) {
        m_grabKeyboard->endGrab(this);
        m_grabKeyboard = nullptr;
    }
#endif

    m_grabbed = false;
}

void WaylandInputMethodContext::showInputPanel()
{
    if (m_resource && m_inputMethod->handle())
        input_method_send_show_input_panel(m_inputMethod->handle(), m_resource);
}

void WaylandInputMethodContext::hideInputPanel()
{
    if (m_resource && m_inputMethod->handle())
        input_method_send_hide_input_panel(m_inputMethod->handle(), m_resource);
}

void WaylandInputMethodContext::setDelegate(WaylandInputMethodContextDelegate* delegate)
{
    m_delegate.reset(delegate);
}

void WaylandInputMethodContextDelegate::sendSurroundingText(wl_resource *resource, const char *text, uint32_t cursor, uint32_t anchor)
{
    if (resource)
        input_method_context_send_surrounding_text(resource, text, cursor, anchor);
}

void WaylandInputMethodContextDelegate::sendEnterKeyType(wl_resource *resource, uint32_t enter_key_type)
{
    if (resource)
        input_method_context_send_enter_key_type(resource, enter_key_type);
}

void WaylandInputMethodContextDelegate::sendContentType(wl_resource *resource, uint32_t hint, uint32_t purpose)
{
    if (resource)
        input_method_context_send_content_type(resource, hint, purpose);
}

void WaylandInputMethodContextDelegate::sendMaxTextLength(wl_resource *resource, uint32_t length)
{
    if (resource)
        input_method_context_send_max_text_length(resource, length);
}

void WaylandInputMethodContextDelegate::sendInvokeAction(wl_resource *resource, uint32_t button, uint32_t index)
{
    if (resource)
        input_method_context_send_invoke_action(resource, button, index);
}

void WaylandInputMethodContextDelegate::sendCommit(wl_resource *resource)
{
    if (resource)
        input_method_context_send_commit(resource);
}

void WaylandInputMethodContextDelegate::sendReset(wl_resource *resource, uint32_t serial)
{
    if (resource)
        input_method_context_send_reset(resource, serial);
}
