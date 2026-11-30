/*
   WaylandServer - Cursor Handling

   Copyright (C) 2020 Free Software Foundation, Inc.

   Author: Riccardo Canalicchio <riccardo.canalicchio(at)gmail.com>
   Date: November 2021

   This file is part of the GNU Objective C Backend Library.

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 2 of the License, or (at your option) any later version.

   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with this library; see the file COPYING.LIB.
   If not, see <http://www.gnu.org/licenses/> or write to the
   Free Software Foundation, 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.
*/

#include "wayland/WaylandServer.h"
#include "cairo/WaylandCairoShmSurface.h"
#import <Foundation/NSUserDefaults.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSView.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSCursor.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSBitmapImageRep.h>
#import <GNUstepGUI/GSWindowDecorationView.h>
#import <GNUstepGUI/GSTheme.h>
#include <linux/input.h>
#include "wayland-cursor.h"

@interface NSWindow (WaylandDecoration)
- (GSWindowDecorationView *)_windowView;
@end


// XXX should this be configurable by the user?
#define DOUBLECLICK_DELAY 300
#define DOUBLECLICK_MOVE_THREASHOLD 3
static void pointer_dispatch_axes(WaylandConfig *wlconfig);

/* NSEvent numbers mouse buttons from zero, rather than using Linux codes. */
static NSInteger pointerButtonNumber(uint32_t button)
{
  return button >= BTN_LEFT ? button - BTN_LEFT : 0;
}

/* Pointer coordinates belong to the focused surface, even during capture. */
static NSPoint pointerLocation(WaylandConfig *config, struct window *target, double x, double y)
{
  struct window *focus = config->pointer.focus;
  if (!focus) return NSMakePoint(-1, -1);
  NSPoint origin = WaylandSurfaceOrigin(focus);
  x += origin.x; y += origin.y;
  if (target) return NSMakePoint(x - target->pos_x, target->height - (y - target->pos_y));
  return NSMakePoint(x, WaylandDesktopBottom(config) - y);
}

static void
pointer_handle_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
		     struct wl_surface *surface, wl_fixed_t sx_w,
		     wl_fixed_t sy_w)
{
  WaylandConfig *wlconfig = data;

  if (!surface) return;
  struct window *window = wl_surface_get_user_data(surface);

  if (window == NULL || window->ignoreMouse)
    {
      return;
    }

  BOOL hadSerial = wlconfig->pointer.serial != 0;
  float sx = wl_fixed_to_double(sx_w), sy = wl_fixed_to_double(sy_w);
  wlconfig->pointer.focus = window;
  wlconfig->pointer.x = sx; wlconfig->pointer.y = sy;
  wlconfig->pointer.serial = wlconfig->event_serial = serial;
  wlconfig->cursor_enter_serial = serial;

  if (wlconfig->pointer.captured)
    {
      return;
    }

  /* Initialization can dispatch newer input through notification-center IPC.
     Cache this enter before those calls, and leave newer pointer state intact. */
  [(WaylandServer *)GSCurrentServer() initializeMouseIfRequired];
  WaylandRefreshCursor(wlconfig);


  NSDebugLog(@"[%d] pointer_handle_enter",window->window_id);

  if (window && hadSerial)
    {
      NSEvent	      *event;
      NSPoint		 eventLocation;
      NSGraphicsContext *gcontext;

      gcontext = GSCurrentContext();
      eventLocation = WaylandSurfacePoint(window, NSMakePoint(sx, sy));

      /* NSMouseEntered must be built with the enter/exit constructor;
       * +mouseEventWithType: rejects it ("mouseEvent with wrong type"). */
      event = [NSEvent enterExitEventWithType:NSMouseEntered
				 location:eventLocation
			    modifierFlags:wlconfig->modifiers
				timestamp:wlconfig->pointer.last_timestamp
			     windowNumber:window->window_id
				  context:gcontext
			      eventNumber:serial
			   trackingNumber:0
				 userData:NULL];

      [GSCurrentServer() postEvent:event atStart:NO];
    }

}

static void
pointer_handle_leave(void *data, struct wl_pointer *pointer, uint32_t serial,
		     struct wl_surface *surface)
{
  WaylandConfig *wlconfig = data;
  /* Preserve the old target if a frame also crosses a surface boundary. */
  pointer_dispatch_axes(wlconfig);

  if (!surface) return;
  struct window *window = wl_surface_get_user_data(surface);

  if (window == NULL || window->ignoreMouse)
    {
      return;
    }

  if (wlconfig->pointer.focus == NULL)
    {
      return;
    }

  [(WaylandServer *)GSCurrentServer() initializeMouseIfRequired];

  if (wlconfig->pointer.focus->window_id == window->window_id
      && wlconfig->pointer.serial)
    {
      if (wlconfig->pointer.captured == NULL)
        {
          window = wlconfig->pointer.focus;
          NSEvent		  *event;
          NSPoint	     eventLocation;
          NSGraphicsContext *gcontext;

          gcontext = GSCurrentContext();

          eventLocation = NSMakePoint(wlconfig->pointer.x, wlconfig->pointer.y);
          /* NSMouseExited is not a plain mouse event: +mouseEventWithType:
           * rejects it ("mouseEvent with wrong type").  This path is reached
           * whenever the pointer leaves while a button is held - notably at
           * the start of a drag - so it must use the enter/exit constructor. */
          event = [NSEvent enterExitEventWithType:NSMouseExited
                          location:eventLocation
                      modifierFlags:0
                          timestamp:wlconfig->pointer.last_timestamp
                      windowNumber:window->window_id
                          context:gcontext
                      eventNumber:serial
                      trackingNumber:0
                          userData:NULL];

          [GSCurrentServer() postEvent:event atStart:NO];
        }
      wlconfig->pointer.focus = NULL;
      wlconfig->cursor_enter_serial = 0;
      WaylandRefreshCursor(wlconfig);
      wlconfig->pointer.serial = serial;
      wlconfig->event_serial = serial;
    }
}

// triggered when the cursor is over a surface
static void
pointer_handle_motion(void *data, struct wl_pointer *pointer, uint32_t time,
		      wl_fixed_t sx_w, wl_fixed_t sy_w)
{
  WaylandConfig *wlconfig = data;
  struct window *focused_window = wlconfig->pointer.focus;

  if (wlconfig->pointer.captured)
    {
      focused_window = wlconfig->pointer.captured;
    }
  if (focused_window == NULL || focused_window->ignoreMouse)
    {
      return;
    }
  float sx = wl_fixed_to_double(sx_w);
  float sy = wl_fixed_to_double(sy_w);

  wlconfig->pointer.last_timestamp = (NSTimeInterval) time / 1000.0;


  [(WaylandServer *)GSCurrentServer() initializeMouseIfRequired];

  if (focused_window && wlconfig->pointer.serial)
    {
      NSEvent	      *event;
      NSEventType	 eventType;
      NSPoint		 eventLocation;
      NSGraphicsContext *gcontext;
      unsigned int	 eventFlags;

      float		 deltaX = sx - wlconfig->pointer.x;
      float		 deltaY = sy - wlconfig->pointer.y;

      gcontext = GSCurrentContext();
      eventLocation = pointerLocation(wlconfig, focused_window, sx, sy);

      eventFlags = wlconfig->modifiers;

      eventType = NSMouseMoved;

      if (wlconfig->pointer.button_state == WL_POINTER_BUTTON_STATE_PRESSED)
        {

          switch (wlconfig->pointer.button)
            {
              case BTN_LEFT:
                eventType = NSLeftMouseDragged;
                break;
              case BTN_RIGHT:
                eventType = NSRightMouseDragged;
                break;
              case BTN_MIDDLE:
              default:
                eventType = NSOtherMouseDragged;
                break;
            }
        }

      event = [NSEvent mouseEventWithType:eventType
				 location:eventLocation
			    modifierFlags:eventFlags
				timestamp:wlconfig->pointer.last_timestamp
			     windowNumber:(int) focused_window->window_id
				  context:gcontext
			      eventNumber:time
			       clickCount:0
				 pressure:1.0 // XXX should this be 0 when no button is pressed?
			     buttonNumber:pointerButtonNumber(wlconfig->pointer.button)
				   deltaX:deltaX
				   deltaY:deltaY
				   deltaZ:0.];

      [GSCurrentServer() postEvent:event atStart:NO];
    }

  wlconfig->pointer.x = sx;
  wlconfig->pointer.y = sy;
}

static void
pointer_handle_button(void *data, struct wl_pointer *pointer, uint32_t serial,
		      uint32_t time, uint32_t button, uint32_t state_w)
{
  WaylandConfig		*wlconfig = data;
  NSEvent			  *event;
  NSEventType		       eventType;
  NSPoint		       eventLocation;
  NSGraphicsContext	    *gcontext;
  unsigned int		       eventFlags;
  float			       deltaX = 0.0;
  float			       deltaY = 0.0;
  int			       clickCount = 1;
  int			       tick;
  int			       buttonNumber;
  enum wl_pointer_button_state state = state_w;

  struct window		*window = wlconfig->pointer.focus;

  if (wlconfig->pointer.captured)
    {
      window = wlconfig->pointer.captured;
    }

  if (window == NULL || window->ignoreMouse)
    {
      return;
    }
  [(WaylandServer *)GSCurrentServer() initializeMouseIfRequired];

  gcontext = GSCurrentContext();
  eventLocation = pointerLocation(wlconfig, window, wlconfig->pointer.x, wlconfig->pointer.y);
  eventFlags = wlconfig->modifiers;
  NSTimeInterval timestamp = (NSTimeInterval) time / 1000.0;

  if (state == WL_POINTER_BUTTON_STATE_PRESSED)
    {
      wlconfig->pointer.button = button;
      if (window->toplevel && !window->server_frame)
        {
          // if the window is a toplevel we check if the event is for resizing or
          // moving the window these actions are delegated to the compositor and
          // therefore we skip forwarding the events to the NSWindow / NSView

          NSWindow *nswindow = GSWindowWithNumber(window->window_id);
          if (nswindow != nil)
            {
              GSStandardWindowDecorationView * wd = (id)[nswindow _windowView];

              NSView *hit = [wd hitTest:eventLocation];
              if ([wd pointInTitleBarRect:eventLocation] && ![hit isKindOfClass:[NSControl class]])
                {
                  xdg_toplevel_move(window->toplevel, wlconfig->seat, serial);
                  window->moving = YES;
                  return;
                }
              if ([wd pointInResizeBarRect:eventLocation])
                {
                  GSResizeEdgeMode mode = [wd resizeModeForPoint:eventLocation];

                  uint32_t edges = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;

                  if (mode == GSResizeEdgeBottomLeftMode)
                    {
                      edges = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
                    }
                  else if (mode == GSResizeEdgeBottomRightMode)
                    {
                      edges = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
                    }
                  else if (mode == GSResizeEdgeBottomMode)
                    {
                      edges = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
                    }

                    xdg_toplevel_resize(window->toplevel, wlconfig->seat, serial,
                                edges);
                    window->resizing = YES;
                    return;
                }
            } // endif nswindow != nil
        } // endif window->toplevel

      NSInteger doubleClickDelay = [[NSUserDefaults standardUserDefaults] integerForKey:@"GSDoubleClickTime"];
      if (doubleClickDelay <= 0) doubleClickDelay = DOUBLECLICK_DELAY;
      if (button == wlconfig->pointer.last_click_button
	  && time - wlconfig->pointer.last_click_time < (uint32_t)doubleClickDelay
	  && fabsf(wlconfig->pointer.x - wlconfig->pointer.last_click_x)
	       < DOUBLECLICK_MOVE_THREASHOLD
	  && fabsf(wlconfig->pointer.y - wlconfig->pointer.last_click_y)
	       < DOUBLECLICK_MOVE_THREASHOLD)
	{
          wlconfig->pointer.last_click_time = 0;
          clickCount++;
        }
      else
        {
          wlconfig->pointer.last_click_button = button;
          wlconfig->pointer.last_click_time = time;
          wlconfig->pointer.last_click_x = wlconfig->pointer.x;
          wlconfig->pointer.last_click_y = wlconfig->pointer.y;
        }
      wlconfig->pointer.serial = serial;
      switch (button)
        {
          case BTN_LEFT:
            eventType = NSLeftMouseDown;
            break;
          case BTN_RIGHT:
            eventType = NSRightMouseDown;
            break;
          case BTN_MIDDLE:
            eventType = NSOtherMouseDown;
            break;
          default:
            eventType = NSOtherMouseDown;
            break;
        }
    }
  else if (state == WL_POINTER_BUTTON_STATE_RELEASED)
    {
      wlconfig->pointer.serial = 0;
      wlconfig->pointer.button = 0;
      if (window->moving)
        {
          window->moving = NO;
          return;
        }
      if (window->resizing)
        {
          window->resizing = NO;
          return;
        }
      switch (button)
        {
          case BTN_LEFT:
            eventType = NSLeftMouseUp;
            break;
          case BTN_RIGHT:
            eventType = NSRightMouseUp;
            break;
          case BTN_MIDDLE:
            eventType = NSOtherMouseUp;
            break;
          default:
            eventType = NSOtherMouseUp;
            break;
        }
    }
  else
    {
      return;
    }
  /* FIXME: unlike in _motion and _axis handlers, the argument used in _button
     is the "serial" of the event, not passed and unavailable in _motion and
     _axis handlers. Is it allowed to pass "serial" as the eventNumber: in
     _button handler, but "time" as the eventNumber: in the _motion and _axis
     handlers? */
  tick = serial;

  buttonNumber = pointerButtonNumber(button);

  event = [NSEvent mouseEventWithType:eventType
			     location:eventLocation
			modifierFlags:eventFlags
			    timestamp:timestamp
			 windowNumber:(int) window->window_id
			      context:gcontext
			  eventNumber:tick
			   clickCount:clickCount
			     pressure:1.0
			 buttonNumber:buttonNumber
			       deltaX:deltaX /* FIXME unused */
			       deltaY:deltaY /* FIXME unused */
			       deltaZ:0.];

  [GSCurrentServer() postEvent:event atStart:NO];

  // store button state for mouse move handlers
  wlconfig->pointer.button_state = state;
  wlconfig->pointer.last_timestamp = timestamp;
  wlconfig->pointer.serial = serial;
  wlconfig->event_serial = serial;
  if (state == WL_POINTER_BUTTON_STATE_PRESSED) WaylandPasteboardInput(wlconfig, serial);
  if (button == BTN_LEFT && state == WL_POINTER_BUTTON_STATE_RELEASED) {
    wlconfig->color_pick_serial = serial;
    wlconfig->color_pick_input_window = window->window_id;
  }

}

// Discrete step information for scroll and other axes.
static void
pointer_handle_frame(void *data, struct wl_pointer *pointer)
{pointer_dispatch_axes(data);}

// Source information for scroll and other axes.
static void
pointer_handle_axis_source(void *data, struct wl_pointer *pointer,
			   uint32_t axis_source)
{
  WaylandConfig *wlconfig = data;
  wlconfig->pointer.axis_source = axis_source;
}

// Stop notification for scroll and other axes.
static void
pointer_handle_axis_stop(void *data, struct wl_pointer *pointer, uint32_t time,
			 uint32_t axis)
{}

// Discrete step information for scroll and other axes.
static void
pointer_handle_axis_discrete(void *data, struct wl_pointer *pointer,
			     uint32_t axis, int discrete)
{
  WaylandConfig *wlconfig=data;
  if(axis>WL_POINTER_AXIS_HORIZONTAL_SCROLL)return;
  wlconfig->pointer.axis_steps[axis]+=discrete;
  wlconfig->pointer.axis_has_steps|=1u<<axis;
}
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
static void
pointer_handle_axis_value120(void *data,struct wl_pointer *pointer,uint32_t axis,int32_t value)
{
  WaylandConfig *wlconfig=data;
  if(axis>WL_POINTER_AXIS_HORIZONTAL_SCROLL)return;
  wlconfig->pointer.axis_value120[axis]+=value;
  wlconfig->pointer.axis_has_value120|=1u<<axis;
}
#endif

// Scroll and other axis notifications.
static void
pointer_handle_axis(void *data, struct wl_pointer *pointer, uint32_t time,
		    uint32_t axis, wl_fixed_t value)
{
  WaylandConfig *wlconfig=data;
  if(axis>WL_POINTER_AXIS_HORIZONTAL_SCROLL)return;
  wlconfig->pointer.axis_distance[axis]+=wl_fixed_to_double(value);
  wlconfig->pointer.axis_pending|=1u<<axis;wlconfig->pointer.axis_time=time;
  if(wlconfig->seat_version<5)pointer_dispatch_axes(wlconfig);
}

/* Normalize protocol input, not scroll-view behavior. High-resolution wheel
 * steps take precedence over discrete steps and raw axis distance. Ten
 * surface units per step is the Wayland client convention; fingers retain
 * their original surface distance. NSScrollView still owns line/page amounts,
 * modifier behavior and clipping. */
static void pointer_dispatch_axes(WaylandConfig *wlconfig)
{
  if(!wlconfig->pointer.axis_pending)return;
  double distance[2]={wlconfig->pointer.axis_distance[0],wlconfig->pointer.axis_distance[1]};
  if(wlconfig->pointer.axis_source==WL_POINTER_AXIS_SOURCE_WHEEL||
     wlconfig->pointer.axis_source==WL_POINTER_AXIS_SOURCE_WHEEL_TILT) {
    for(unsigned axis=0;axis<2;axis++) {
      if(wlconfig->pointer.axis_has_value120&(1u<<axis))distance[axis]=wlconfig->pointer.axis_value120[axis]/120.0*10;
      else if(wlconfig->pointer.axis_has_steps&(1u<<axis))distance[axis]=wlconfig->pointer.axis_steps[axis]*10.0;
    }
  }
  uint32_t time=wlconfig->pointer.axis_time;
  memset(wlconfig->pointer.axis_distance,0,sizeof(wlconfig->pointer.axis_distance));
  memset(wlconfig->pointer.axis_steps,0,sizeof(wlconfig->pointer.axis_steps));
  memset(wlconfig->pointer.axis_value120,0,sizeof(wlconfig->pointer.axis_value120));
  wlconfig->pointer.axis_pending=wlconfig->pointer.axis_has_steps=wlconfig->pointer.axis_has_value120=0;
  NSEvent		  *event;
  NSPoint	     eventLocation;
  NSGraphicsContext *gcontext;
  unsigned int	     eventFlags;
  int		     clickCount = 1;
  int		     buttonNumber;

  struct window *window = wlconfig->pointer.focus;
  if (!window || window->ignoreMouse)
    {
      return;
    }

  [(WaylandServer *)GSCurrentServer() initializeMouseIfRequired];

  gcontext = GSCurrentContext();
  eventLocation
    = WaylandSurfacePoint(window, NSMakePoint(wlconfig->pointer.x, wlconfig->pointer.y));
  eventFlags = wlconfig->modifiers;

  if (wlconfig->pointer.axis_source != WL_POINTER_AXIS_SOURCE_WHEEL)
  {
    //axis_source == WL POINTER AXIS SOURCE FINGER
    //axis_source == WL POINTER AXIS SOURCE CONTINUOUS
    // XXX the scroll is from trackpad we should calculate
    // the momentumPhase
    NSDebugLog(@"touch scroll");
  }

  CGFloat deltaX=distance[WL_POINTER_AXIS_HORIZONTAL_SCROLL]*wlconfig->mouse_scroll_multiplier;
  /* Wayland Y is positive down; NSEvent Y is positive up. */
  CGFloat deltaY=-distance[WL_POINTER_AXIS_VERTICAL_SCROLL]*wlconfig->mouse_scroll_multiplier;

  /* FIXME: X11 backend uses the XGetPointerMapping()-returned values from
     its map_return argument as constants for buttonNumber. As the variant
     with buttonNumber: seems to be a GNUstep extension, and the value
     internal, it might be ok to just not provide any value here.
     If this is truly correct, please update this comment to document
     the correctness of doing so. */
  buttonNumber = 0;

  event = [NSEvent mouseEventWithType:NSScrollWheel
			     location:eventLocation
			modifierFlags:eventFlags
			    timestamp:(NSTimeInterval) time / 1000.0
			 windowNumber:(int) window->window_id
			      context:gcontext
			  eventNumber:time
			   clickCount:clickCount
			     pressure:1.0
			 buttonNumber:buttonNumber
			       deltaX:deltaX
			       deltaY:deltaY
			       deltaZ:0.];

  [GSCurrentServer() postEvent:event atStart:NO];
}

// the Seat category uses this listener
const struct wl_pointer_listener pointer_listener
  = {.enter=pointer_handle_enter,.leave=pointer_handle_leave,
     .motion=pointer_handle_motion,.button=pointer_handle_button,
     .axis=pointer_handle_axis,.frame=pointer_handle_frame,
     .axis_source=pointer_handle_axis_source,.axis_stop=pointer_handle_axis_stop,
     .axis_discrete=pointer_handle_axis_discrete,
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
     .axis_value120=pointer_handle_axis_value120,
#endif
    };

@implementation
WaylandServer (Cursor)
- (NSPoint)mouselocation
{
  return [self mouseLocationOnScreen:-1 window:NULL];
}

- (NSPoint)mouseLocationOnScreen:(int)aScreen window:(int *)win
{
  if (win) *win = wlconfig->pointer.focus ? wlconfig->pointer.focus->window_id : 0;
  return pointerLocation(wlconfig, NULL, wlconfig->pointer.x, wlconfig->pointer.y);
}

- (BOOL)capturemouse:(int)win
{
  struct window *window = get_window_with_id(wlconfig, win);
  wlconfig->pointer.captured = window;
  return YES;
}

- (void)releasemouse
{
  wlconfig->pointer.captured = NULL;
}

- (void)setMouseLocation:(NSPoint)mouseLocation onScreen:(int)aScreen
{
  NSDebugLog(@"setMouseLocation: not supported");
}

- (void)setIgnoreMouse:(BOOL)ignoreMouse :(int)win
{
  struct window *window = get_window_with_id(wlconfig, win);
  if (window)
    {
      window->ignoreMouse = ignoreMouse;
    }
}

- (void)initializeMouseIfRequired
{
  if (!_mouseInitialized)
    {
      [self initializeMouse];
    }
}

- (void)initializeMouse
{
  _mouseInitialized = YES;


  [self mouseOptionsChanged:nil];
  [[NSDistributedNotificationCenter defaultCenter]
    addObserver:self
       selector:@selector(mouseOptionsChanged:)
	   name:NSUserDefaultsDidChangeNotification
	 object:nil];
}

- (void)mouseOptionsChanged:(NSNotification *)aNotif
{
  NSUserDefaults *defs = [NSUserDefaults standardUserDefaults];

  wlconfig->mouse_scroll_multiplier =
    [defs integerForKey:@"GSMouseScrollMultiplier"];
  if (wlconfig->mouse_scroll_multiplier < 0.0001f)
    {
      wlconfig->mouse_scroll_multiplier = 1.0f;
    }
}
@end
