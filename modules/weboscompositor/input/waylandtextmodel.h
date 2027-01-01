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

#ifndef WAYLANDTEXTMODEL_H
#define WAYLANDTEXTMODEL_H

#include <QObject>
#include <QPointer>
#include <QString>
#include <QWaylandSeat>
#include <QWaylandSurface>

#include <wayland-server.h>
#include <wayland-text-server-protocol.h>
#include "waylandinputmethod.h"
#include "waylandinputpanel.h"

class WaylandInputMethodContext;
class WaylandTextModelFactory;
class WebOSSurfaceItem;

class WEBOS_COMPOSITOR_EXPORT WaylandTextModelDelegate
{
public:
    virtual ~WaylandTextModelDelegate() {}
    virtual void commitString(wl_resource* resource, uint32_t serial, const char *text);
    virtual void preEditString(wl_resource *resource, uint32_t serial, const char *text, const char* commit);
    virtual void preEditStyling(wl_resource *resource, uint32_t serial, uint32_t index, uint32_t length, uint32_t style);
    virtual void preEditCursor(wl_resource *resource, uint32_t serial, int32_t index);
    virtual void deleteSurroundingText(wl_resource *resource, uint32_t serial, int32_t index, uint32_t length);
    virtual void cursorPosition(wl_resource *resource, uint32_t serial, int32_t index, int32_t anchor);
    virtual void modifiersMap(wl_resource *resource, struct wl_array *map);
    virtual void keySym(wl_resource *resource, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers);
    virtual void sendEntered(wl_resource* resource, wl_resource* surface);
    virtual void sendLeft(wl_resource* resource);
    virtual void sendInputPanelState(wl_resource* resource, uint32_t state);
    virtual void sendInputPanelRect(wl_resource* resource, int32_t x, int32_t y,
                                    uint32_t width, uint32_t height);
};

class WEBOS_COMPOSITOR_EXPORT WaylandTextModel : public QObject {

    Q_OBJECT

public:
    WaylandTextModel(WaylandTextModelFactory *, struct wl_client *client, struct wl_resource *resource, uint32_t id);
    ~WaylandTextModel();

    void commitString(uint32_t serial, const char *text);
    void preEditString(uint32_t serial, const char *text, const char* commit);
    void preEditStyling(uint32_t serial, uint32_t index, uint32_t length, uint32_t style);
    void preEditCursor(uint32_t serial, int32_t index);
    void deleteSurroundingText(uint32_t serial, int32_t index, uint32_t length);
    void cursorPosition(uint32_t serial, int32_t index, int32_t anchor);
    void modifiersMap(struct wl_array *map);
    void keySym(uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers);

    void sendEntered();
    void sendLeft();

    /*!
     * Suspends this activation because its surface's item lost the Qt focus:
     * the input method's context ends and the panel is hidden, and the
     * activation comes back by itself once the item has the focus again and
     * its surface the seat's keyboard (resumeIfFocused()). Only for the focus:
     * a field that loses the input method to another field is not suspended,
     * or both would come back. Call it only while this is the input method's
     * active model.
     *
     * The client is not sent a leave. Chromium drops its text model on a leave
     * and makes a new one only when the page's text input state changes, which
     * its window getting the focus back is not. Measured on a Q25: with a leave
     * the field that was focused when its card went to the card stack had no
     * text model left on its return - the caret showed, and the keys took no
     * input method - until the card was minimized and opened once more.
     * Without one it keeps the model and believes it active, and the enter of
     * the resume is all it needs.
     */
    void suspend();
    bool isSuspended() const { return m_suspended; }
    //! An input method has come: the fields that were activated while there
    //! was none get it, where their surface has the focus.
    static void inputMethodArrived();

    //! For a field of the compositor's own, which no surface is behind. Whatever
    //! has \a method now loses it. False when it is not allowed to be used.
    bool activateWithoutSurface(WaylandInputMethod *method);
    void deactivateWithoutSurface();
    //! What a client says of its field, for one the compositor has itself: as
    //! set_content_type with set_enter_key_type, set_surrounding_text, and
    //! show_input_panel or hide_input_panel. Kept as a client's is, for an
    //! activation that is carried out later.
    void describeField(uint32_t hint, uint32_t purpose, uint32_t enterKeyType);
    void setSurroundingText(const QString &text, uint32_t cursor, uint32_t anchor);
    void requestPanel(bool shown);

    //! As a client's hide_input_panel: a resumed activation does not bring the
    //! panel back either.
    void hidePanel();

    //! What the client last sent for its field, kept while the input method
    //! is not listening, to hand to it again when an activation resumes. A
    //! text model lives as long as one activation of a field, so none of it is
    //! left over from another field.
    struct FieldState {
        bool hasContentType = false;
        uint32_t hint = 0;
        uint32_t purpose = 0;
        bool hasEnterKeyType = false;
        uint32_t enterKeyType = 0;
        bool hasMaxTextLength = false;
        uint32_t maxTextLength = 0;
        bool hasSurroundingText = false;
        QString surroundingText;
        uint32_t cursor = 0;
        uint32_t anchor = 0;
        //! Whether the client last asked for the panel to be shown.
        bool panelRequested = false;
    };
    const FieldState &fieldState() const { return m_fieldState; }

    static void textModelSetSurroundingText(struct wl_client *client, struct wl_resource *resource, const char *text, uint32_t cursor, uint32_t anchor);
    static void textModelActivate(struct wl_client *client, struct wl_resource *resource, uint32_t serial, struct wl_resource *seat, struct wl_resource *surface);
    static void textModelDeactivate(struct wl_client *client, struct wl_resource *resource, struct wl_resource *seat);
    static void textModelReset(struct wl_client *client, struct wl_resource *resource, uint32_t serial);
    static void textModelSetCursorRectangle(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, int32_t width, int32_t height);
    static void textModelSetContentType(struct wl_client *client, struct wl_resource *resource, uint32_t hint, uint32_t purpose);
    static void textModelSetEnterKeyType(struct wl_client *client, struct wl_resource *resource, uint32_t enter_key_type);
    static void textModelInvokeAction(struct wl_client *client, struct wl_resource *resource, uint32_t button, uint32_t index);
    static void textModelCommit(struct wl_client *client, struct wl_resource *resource);
    static void textModelSetMaxTextLength(struct wl_client *client, struct wl_resource *resource, uint32_t length);
    static void textModelSetPlatformData(struct wl_client *client, struct wl_resource *resource, const char *text);
    static void textModelShowInputPanel(struct wl_client *client, struct wl_resource *resource);
    static void textModelHideInputPanel(struct wl_client *client, struct wl_resource *resource);
    static void textModelSetInputPanelRect(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y, uint32_t width, uint32_t height);
    static void textModelResetInputPanelRect(struct wl_client *client, struct wl_resource *resource);

    static void destroyTextModel(struct wl_resource *resource);

    wl_resource* handle() { return m_resource; }

    bool isActive() const { return m_active; }

    bool isAllowed() const { return m_inputMethod && m_inputMethod->allowed(); }
    WaylandInputMethod *inputMethod() const { return m_inputMethod; }
    void setInputMethod(WaylandInputMethod *method, WebOSSurfaceItem *item);
    //! The scene item of the surface this text model was last activated on.
    WebOSSurfaceItem *surfaceItem() const;
    WaylandTextModelFactory *factory() const { return m_factory; }
    void setDelegate(WaylandTextModelDelegate *delegate);

    //! Where the client last said the caret is, in its surface's coordinates,
    //! and whether it has said so at all. A text model lives as long as one
    //! activation of a field, so this is never left over from another one.
    bool hasCursorRectangle() const { return m_hasCursorRectangle; }
    QRect cursorRectangle() const { return m_cursorRectangle; }

public slots:
    void sendInputPanelState(const WaylandInputPanel::InputPanelState state) const;
    void sendInputPanelRect(const QRect& geometry) const;
    void handleActiveFocusChanged();
    void handleKeyboardFocusChanged(QWaylandSurface *newFocus, QWaylandSurface *oldFocus);

signals:
    void activated();
    //! An activation the compositor had suspended is back: the context starts
    //! the input method again and hands it fieldState().
    void resumed();
    void deactivated();
    void destroyed();
    void reset(uint32_t serial);
    void contentTypeChanged(uint32_t hint, uint32_t purpose);
    void enterKeyTypeChanged(uint32_t enter_key_type);
    void surroundingTextChanged(const QString& text, uint32_t cursor, uint32_t anchor);
    void commit();
    void showInputPanel();
    void hideInputPanel();
    void actionInvoked(uint32_t button, uint32_t index);
    void maxTextLengthChanged(uint32_t length);
    void platformDataChanged(const QString& text);
    void cursorRectangleChanged();

private:
    static const struct text_model_interface textModelImplementation;

    //! Follow the focus of the surface the client activated on: its item's Qt
    //! focus and the seat's keyboard focus, which are not the same thing.
    void watchFocus(QWaylandSurface *surface);
    //! Whether the surface the client activated on has both foci right now.
    bool surfaceHasFocus() const;
    //! Resume a suspended activation if its surface has the focus back. Run
    //! queued from the focus signals, so that the item's focusInEvent() has
    //! given the surface the seat's keyboard first.
    void resumeIfFocused();
    //! Only one field per surface is brought back: the last one to be
    //! suspended, and none once another field of it is active. Forgets the
    //! surface's others. Fields of other surfaces wait for their own.
    void claimResume(bool suspended);

    QPointer<WaylandInputMethod> m_inputMethod;
    WaylandInputMethodContext* m_context;
    struct ::wl_resource* m_resource;
    struct ::wl_resource* m_surface;
    QPointer<WebOSSurfaceItem> m_surfaceItem;
    bool m_active;
    WaylandTextModelFactory *m_factory;
    QRect m_preferredPanelRect;
    QRect m_cursorRectangle;
    bool m_hasCursorRectangle = false;
    QScopedPointer<WaylandTextModelDelegate> m_delegate;
    //! The surface the client asked to activate on, as an object that knows
    //! when it is gone: m_surface is a bare resource.
    QPointer<QWaylandSurface> m_focusSurface;
    //! The seat whose keyboard focus is followed.
    QPointer<QWaylandSeat> m_seat;
    bool m_suspended = false;
    FieldState m_fieldState;
};
#endif
