/* Provider loading and ABI forwarding only; no UI implementation. GPL-2.0-or-later. */
#include "NativeUI.h"
#include <dlfcn.h>
#include <pthread.h>
#include <math.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

static pthread_once_t once=PTHREAD_ONCE_INIT;
static const NXSNativeUIAPI *api;
static char error[512];
static void load_provider(void)
{
  const char *path=getenv("NEXTSPACE_NATIVE_UI_PROVIDER");
  if(!path||!*path)path="libnextspace-native-ui-gnustep.so.1";
  void *library=dlopen(path,RTLD_NOW|RTLD_LOCAL);
  if(!library){snprintf(error,sizeof(error),"%s",dlerror());return;}
  const NXSNativeUIAPI *(*provider)(uint32_t)=dlsym(library,"nxs_native_ui_provider");
  if(!provider){snprintf(error,sizeof(error),"Native UI provider has no ABI entry point");return;}
  const NXSNativeUIAPI *candidate=provider(NXS_NATIVE_UI_ABI);
  if(!candidate||candidate->version!=NXS_NATIVE_UI_ABI||candidate->size<NXS_NATIVE_UI_CORE_SIZE) {
    snprintf(error,sizeof(error),"Unsupported native UI provider ABI");return;
  }
  if(!candidate->scroller_create||!candidate->scroller_destroy||!candidate->scroller_width||
     !candidate->scroller_sync||!candidate->scroller_draw||!candidate->scroller_part||
     !candidate->scroller_track||!candidate->scroller_send||!candidate->scroller_tracking||
     !candidate->scroller_hit_part||!candidate->control_create||!candidate->control_destroy||
     !candidate->control_sync||!candidate->control_state||!candidate->control_size||
     !candidate->control_draw||!candidate->control_track||!candidate->control_send) {
    snprintf(error,sizeof(error),"Incomplete native UI provider ABI");return;
  }
  /* Objective-C classes and active controls can outlive a caller. Keep this
   * provider loaded for the process lifetime rather than unloading its code. */
  api=candidate;
}
const NXSNativeUIAPI *nxs_native_ui_api(void){pthread_once(&once,load_provider);return api;}
const char *nxs_native_ui_error(void){nxs_native_ui_api();return error;}
NXSControl *nxs_control_create(int kind,NXSControlChanged changed,NXSPump pump,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_create(kind,changed,pump,context):NULL;}
int nxs_control_destroy(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_destroy(c):0;}
int nxs_control_sync(NXSControl *c,const NXSControlConfig *config)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_sync(c,config):0;}
NXSControlState nxs_control_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_state(c):(NXSControlState){0};}
NXSSize nxs_control_size(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_size(c):(NXSSize){0};}
NXSBitmap nxs_control_draw(NXSControl *c,double scale)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return p?p->control_draw(c,scale):(NXSBitmap){0};}
void nxs_control_track(NXSControl *c,double x,double y,unsigned m)
{const NXSNativeUIAPI *p=nxs_native_ui_api();if(p)p->control_track(c,x,y,m);}
void nxs_control_send(NXSControl *c,int event,double x,double y,unsigned m)
{const NXSNativeUIAPI *p=nxs_native_ui_api();if(p)p->control_send(c,event,x,y,m);}
#define HAS_INPUT(p, field) ((p) && (p)->size >= offsetof(NXSNativeUIAPI, field)+sizeof((p)->field) && (p)->field)
NXSBitmap nxs_control_draw_placed(NXSControl *c,double scale,NXSPoint position,NXSSize client,NXSPoint *offset)
{
  if (!offset) return (NXSBitmap){0};
  *offset=(NXSPoint){0,0};
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,control_draw_placed)?api->control_draw_placed(c,scale,position,client,offset):
                                            nxs_control_draw(c,scale);
}
int nxs_control_list_appearance(NXSListAppearance *appearance)
{
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,control_list_appearance) && api->control_list_appearance(appearance);
}
int nxs_control_outline_appearance(NXSListAppearance *appearance)
{
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,control_outline_appearance) && api->control_outline_appearance(appearance);
}
int nxs_control_label_colors(uint32_t *normal,uint32_t *disabled)
{
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,control_label_colors) && api->control_label_colors(normal,disabled);
}
NXSBitmap nxs_popover_frame(NXSSize size,double scale)
{
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,popover_frame)?api->popover_frame(size,scale):(NXSBitmap){0};
}
int nxs_control_field_appearance(NXSControl *control,NXSFieldAppearance *appearance)
{
  const NXSNativeUIAPI *api=nxs_native_ui_api();
  return HAS_INPUT(api,control_field_appearance) && api->control_field_appearance(control,appearance);
}
NXSColorDialog *nxs_color_dialog_open(const NXSColorModel *color,int alpha,const char *title,const char *parent)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return HAS_INPUT(p,color_dialog_destroy) && p->color_dialog_open && p->color_dialog_result
      ? p->color_dialog_open(color,alpha,title,parent) : NULL;
}
int nxs_color_dialog_result(NXSColorDialog *dialog,NXSColorModel *color)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return HAS_INPUT(p,color_dialog_result) ? p->color_dialog_result(dialog,color) : NXS_COLOR_CANCELLED;
}
int nxs_color_dialog_sync(NXSColorDialog *dialog,const NXSColorModel *color)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return HAS_INPUT(p,color_dialog_sync) && p->color_dialog_sync(dialog,color);
}
void nxs_color_dialog_destroy(NXSColorDialog *dialog)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  if(HAS_INPUT(p,color_dialog_destroy)) p->color_dialog_destroy(dialog);
}
int nxs_color_dialog_activate(NXSColorDialog *dialog,const char *token)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return HAS_INPUT(p,color_dialog_activate) && p->color_dialog_activate(dialog,token);
}

NXSFontDialog *nxs_font_dialog_open(const char *font_name,double points,const char *title,
                                  const char *parent,NXSFontFilter filter,void *context)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,font_dialog_activate) && provider->font_dialog_open &&
    provider->font_dialog_result && provider->font_dialog_destroy && provider->font_dialog_activate ?
    provider->font_dialog_open(font_name,points,title,parent,filter,context) : NULL;
}

int nxs_font_dialog_result(NXSFontDialog *dialog,const char **font_name,double *points)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,font_dialog_result) && provider->font_dialog_result ?
    provider->font_dialog_result(dialog,font_name,points) : NXS_FONT_CANCELLED;
}

void nxs_font_dialog_destroy(NXSFontDialog *dialog)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  if (HAS_INPUT(provider,font_dialog_destroy) && provider->font_dialog_destroy)
    provider->font_dialog_destroy(dialog);
}

int nxs_font_dialog_activate(NXSFontDialog *dialog,const char *token)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,font_dialog_activate) && provider->font_dialog_activate &&
    provider->font_dialog_activate(dialog,token);
}

NXSAlert *nxs_alert_open(const NXSAlertConfig *config)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,alert_enable_button) && provider->alert_open &&
    provider->alert_destroy && provider->alert_take_response && provider->alert_activate &&
    provider->alert_enable_button ? provider->alert_open(config) : NULL;
}

void nxs_alert_destroy(NXSAlert *alert)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  if (HAS_INPUT(provider,alert_destroy) && provider->alert_destroy)
    provider->alert_destroy(alert);
}

int nxs_alert_take_response(NXSAlert *alert)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,alert_take_response) && provider->alert_take_response ?
    provider->alert_take_response(alert) : NXS_ALERT_CLOSED;
}

int nxs_alert_activate(NXSAlert *alert,const char *token)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  return HAS_INPUT(provider,alert_activate) && provider->alert_activate &&
    provider->alert_activate(alert,token);
}

void nxs_alert_enable_button(NXSAlert *alert,unsigned index,int enabled)
{
  const NXSNativeUIAPI *provider=nxs_native_ui_api();
  if (HAS_INPUT(provider,alert_enable_button) && provider->alert_enable_button)
    provider->alert_enable_button(alert,index,enabled);
}
int nxs_scroller_layout(NXSSize size,NXSRect *clip)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return clip&&HAS_INPUT(p,scroller_layout)?p->scroller_layout(size,clip):0;}
unsigned nxs_control_list_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_items)&&HAS_INPUT(p,control_list_state)&&HAS_INPUT(p,control_list_selection)&&HAS_INPUT(p,control_list_item_rect)&&HAS_INPUT(p,control_list_scroll)?NXS_LIST_ITEMS:0;}
int nxs_control_list_items(NXSControl *c,const NXSListItem *items,uint32_t count,unsigned flags,uint64_t key)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_items)?p->control_list_items(c,items,count,flags,key):0;}
NXSListState nxs_control_list_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_state)?p->control_list_state(c):(NXSListState){.size=sizeof(NXSListState)};}
size_t nxs_control_list_selection(NXSControl *c,uint64_t *items,size_t capacity)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_selection)?p->control_list_selection(c,items,capacity):0;}
NXSRect nxs_control_list_item_rect(NXSControl *c,uint64_t id)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_item_rect)?p->control_list_item_rect(c,id):(NXSRect){0};}
int nxs_control_list_scroll(NXSControl *c,double x,double y)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_list_scroll)?p->control_list_scroll(c,x,y):0;}
int nxs_control_scroll_geometry(NXSControl *c,NXSScrollGeometry *geometry)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_scroll_geometry)?p->control_scroll_geometry(c,geometry):0;}
unsigned nxs_control_scroll_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_scroll_geometry)?NXS_SCROLL_GEOMETRY:0;}
int nxs_control_item_at_point(NXSControl *c,double x,double y,uint64_t *identifier)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_item_at_point)?p->control_item_at_point(c,x,y,identifier):0;}
unsigned nxs_control_item_hit_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_item_at_point)?1:0;}
double nxs_control_backing_scale(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_backing_scale)?p->control_backing_scale(c):0;}
unsigned nxs_control_activation_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_perform_click)?1:0;}
int nxs_control_perform_click(NXSControl *c,uint64_t item)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return c&&HAS_INPUT(p,control_perform_click)?p->control_perform_click(c,item):0;}
unsigned nxs_control_pointer_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_track_clicks)?NXS_POINTER_CLICK_COUNT:0;}
int nxs_control_track_clicks(NXSControl *c,double x,double y,unsigned m,unsigned clicks)
{
  if(!c||!clicks||clicks>INT_MAX||!isfinite(x)||!isfinite(y))return 0;
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  if(HAS_INPUT(p,control_track_clicks))return p->control_track_clicks(c,x,y,m,clicks);
  if(p&&c&&clicks==1){p->control_track(c,x,y,m);return 1;}
  return 0;
}
unsigned nxs_control_input_capabilities(void)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return (HAS_INPUT(p,control_focus)&&HAS_INPUT(p,control_focused)?NXS_INPUT_FOCUS:0) |
    (HAS_INPUT(p,control_key)?NXS_INPUT_KEYBOARD:0);
}
int nxs_control_focus(NXSControl *c,int focused)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_focus)?p->control_focus(c,focused):0;}
int nxs_control_focused(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_focused)?p->control_focused(c):0;}
int nxs_control_key(NXSControl *c,const NXSKeyEvent *event)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_key)?p->control_key(c,event):NXS_INPUT_UNHANDLED;}
unsigned nxs_edit_bindings_capabilities(void)
{
  const NXSNativeUIAPI *p=nxs_native_ui_api();
  return HAS_INPUT(p,edit_bindings_create)&&HAS_INPUT(p,edit_bindings_destroy)&&
    HAS_INPUT(p,edit_bindings_reset)&&HAS_INPUT(p,edit_bindings_resolve);
}
NXSEditBindings *nxs_edit_bindings_create(void)
{return nxs_edit_bindings_capabilities()?nxs_native_ui_api()->edit_bindings_create():NULL;}
void nxs_edit_bindings_destroy(NXSEditBindings *bindings)
{const NXSNativeUIAPI *p=nxs_native_ui_api();if(bindings&&HAS_INPUT(p,edit_bindings_destroy))p->edit_bindings_destroy(bindings);}
void nxs_edit_bindings_reset(NXSEditBindings *bindings)
{const NXSNativeUIAPI *p=nxs_native_ui_api();if(bindings&&HAS_INPUT(p,edit_bindings_reset))p->edit_bindings_reset(bindings);}
int nxs_edit_bindings_resolve(NXSEditBindings *bindings,const NXSKeyEvent *event,NXSEditCommand receive,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return bindings&&HAS_INPUT(p,edit_bindings_resolve)?p->edit_bindings_resolve(bindings,event,receive,context):NXS_EDIT_UNBOUND;}
unsigned nxs_physical_modifier(unsigned modifier)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,physical_modifier)?p->physical_modifier(modifier):0;}
unsigned nxs_native_ui_event_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,dispatch_events)&&HAS_INPUT(p,control_needs_display)?NXS_EVENTS:0;}
double nxs_native_ui_dispatch_events(double maximum_wait)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,dispatch_events)?p->dispatch_events(maximum_wait):-1;}
int nxs_control_needs_display(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_needs_display)?p->control_needs_display(c):0;}
unsigned nxs_control_range_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_set_step)?NXS_RANGE_STEP:0;}
int nxs_control_set_step(NXSControl *c,double step)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_set_step)?p->control_set_step(c,step):0;}
unsigned nxs_control_popup_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_items)&&HAS_INPUT(p,control_popup_state)&&HAS_INPUT(p,control_popup_item_rect)&&HAS_INPUT(p,control_set_screen_origin)?NXS_POPUP_ITEMS:0;}
int nxs_control_popup_items(NXSControl *c,const NXSPopupItem *items,uint32_t count,int selected)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_items)?p->control_popup_items(c,items,count,selected):0;}
unsigned nxs_control_popup_title_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_title)?1:0;}
int nxs_control_popup_title(NXSControl *c,const char *title)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_title)?p->control_popup_title(c,title):0;}
unsigned nxs_control_radio_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_radio_items)&&HAS_INPUT(p,control_radio_state)&&HAS_INPUT(p,control_radio_item_rect)?NXS_RADIO_GROUP|(HAS_INPUT(p,control_radio_cell_size)?NXS_RADIO_CELL_SIZE:0):0;}
int nxs_control_radio_items(NXSControl *c,const NXSRadioItem *items,uint32_t count,uint32_t columns,uint64_t selected,uint64_t key)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_radio_items)?p->control_radio_items(c,items,count,columns,selected,key):0;}
NXSRadioState nxs_control_radio_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_radio_state)?p->control_radio_state(c):(NXSRadioState){.size=sizeof(NXSRadioState)};}
NXSRect nxs_control_radio_item_rect(NXSControl *c,uint64_t identifier)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_radio_item_rect)?p->control_radio_item_rect(c,identifier):(NXSRect){0};}
int nxs_control_radio_cell_size(NXSControl *c,double width,double height)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_radio_cell_size)?p->control_radio_cell_size(c,width,height):0;}
NXSPopupState nxs_control_popup_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_state)?p->control_popup_state(c):(NXSPopupState){.size=sizeof(NXSPopupState),.highlighted=-1};}
NXSRect nxs_control_popup_item_rect(NXSControl *c,int index)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_item_rect)?p->control_popup_item_rect(c,index):(NXSRect){0};}
int nxs_control_set_screen_origin(NXSControl *c,double x,double y)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_set_screen_origin)?p->control_set_screen_origin(c,x,y):0;}
int nxs_control_set_screen_bounds(NXSControl *c,NXSRect bounds)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_set_screen_bounds)?p->control_set_screen_bounds(c,bounds):0;}
unsigned nxs_native_ui_source_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,event_source_create)&&HAS_INPUT(p,event_source_destroy)?1:0;}
NXSEventSource *nxs_native_ui_source_create(int descriptor)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,event_source_create)?p->event_source_create(descriptor):NULL;}
int nxs_native_ui_source_destroy(NXSEventSource *source)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,event_source_destroy)?p->event_source_destroy(source):0;}
unsigned nxs_control_popup_open_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_open)?1:0;}
int nxs_control_popup_open(NXSControl *c,int open)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_popup_open)?p->control_popup_open(c,open):0;}
unsigned nxs_control_text_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_sync)&&HAS_INPUT(p,control_text_get)?
  NXS_TEXT_EDITING|(HAS_INPUT(p,control_text_filter)?NXS_TEXT_FILTER:0)|
  (HAS_INPUT(p,control_text_command)?NXS_TEXT_COMMAND:0)|
  (HAS_INPUT(p,control_text_capabilities)?p->control_text_capabilities():0)|
  (HAS_INPUT(p,control_text_viewport)&&HAS_INPUT(p,control_text_scroll)?NXS_TEXT_VIEWPORT:0)|
  (HAS_INPUT(p,control_text_geometry)?NXS_TEXT_GEOMETRY:0):0;}
NXSTextViewport nxs_control_text_viewport(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_viewport)?p->control_text_viewport(c):(NXSTextViewport){0};}
int nxs_control_text_scroll(NXSControl *c,double x,double y)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_scroll)?p->control_text_scroll(c,x,y):0;}
int nxs_control_text_geometry(NXSControl *c,NXSTextGeometry *geometry)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_geometry)?p->control_text_geometry(c,geometry):0;}
unsigned nxs_control_wheel_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_wheel)?NXS_WHEEL_EVENTS:0;}
int nxs_control_wheel(NXSControl *c,const NXSWheelEvent *event)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_wheel)?p->control_wheel(c,event):0;}
int nxs_control_text_sync(NXSControl *c,const NXSTextModel *model)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_sync)?p->control_text_sync(c,model):0;}
size_t nxs_control_text_get(NXSControl *c,char *buffer,size_t capacity,NXSTextState *state)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_get)?p->control_text_get(c,buffer,capacity,state):0;}
int nxs_control_text_filter(NXSControl *c,NXSTextShouldChange filter,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_filter)?p->control_text_filter(c,filter,context):0;}
const char *nxs_control_text_command(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_command)?p->control_text_command(c):NULL;}
unsigned nxs_control_command_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_command_filter)?1:0;}
int nxs_control_command_filter(NXSControl *c,NXSCommandFilter filter,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_command_filter)?p->control_command_filter(c,filter,context):0;}
unsigned nxs_native_ui_menu_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_create)&&HAS_INPUT(p,menu_destroy)&&HAS_INPUT(p,menu_items)&&HAS_INPUT(p,menu_show)&&HAS_INPUT(p,menu_key)&&HAS_INPUT(p,menu_state)?NXS_MENU_MODELS|(HAS_INPUT(p,menu_cancel)?NXS_MENU_CANCEL:0)|(HAS_INPUT(p,menu_lifecycle)&&HAS_INPUT(p,menu_branch_items)?NXS_MENU_LIFECYCLE:0)|(HAS_INPUT(p,menu_key_query)?NXS_MENU_KEY_QUERY:0)|(HAS_INPUT(p,menu_model_flags)&&(p->menu_model_flags&NXS_MENU_ENABLED_SNAPSHOT)?NXS_MENU_STATE_SNAPSHOTS:0)|(HAS_INPUT(p,menu_popup)&&HAS_INPUT(p,menu_auxiliary_parent)&&HAS_INPUT(p,menu_auxiliary_activate)?NXS_MENU_CONTEXT_POPUPS:0)|(HAS_INPUT(p,menu_popup_choice)?NXS_MENU_CHOICE_POPUPS:0):0;}
NXSMenu *nxs_menu_create(const char *title,NXSMenuCommand command,NXSPump pump,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return nxs_native_ui_menu_capabilities()?p->menu_create(title,command,pump,context):NULL;}
int nxs_menu_destroy(NXSMenu *menu)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_destroy)?p->menu_destroy(menu):0;}
int nxs_menu_items(NXSMenu *menu,const NXSMenuItem *items,uint32_t count)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_items)?p->menu_items(menu,items,count):0;}
int nxs_menu_show(NXSMenu *menu,int visible)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_show)?p->menu_show(menu,visible):0;}
int nxs_menu_key(NXSMenu *menu,const NXSKeyEvent *event)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_key)?p->menu_key(menu,event):0;}
int nxs_menu_key_query(NXSMenu *menu,const NXSKeyEvent *event)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_key_query)?p->menu_key_query(menu,event):0;}
NXSMenuState nxs_menu_state(NXSMenu *menu,int index)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_state)?p->menu_state(menu,index):(NXSMenuState){.size=sizeof(NXSMenuState),.highlighted=-1};}
int nxs_menu_cancel(NXSMenu *menu)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_cancel)?p->menu_cancel(menu):0;}
int nxs_menu_lifecycle(NXSMenu *menu,NXSMenuLifecycle callback,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_lifecycle)?p->menu_lifecycle(menu,callback,context):0;}
int nxs_menu_branch_items(NXSMenu *menu,uint64_t branch,const NXSMenuItem *items,uint32_t count)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_branch_items)?p->menu_branch_items(menu,branch,items,count):0;}
unsigned nxs_control_tab_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_tab_items)&&HAS_INPUT(p,control_tab_state)&&HAS_INPUT(p,control_tab_item_rect)?NXS_TAB_ITEMS:0;}
int nxs_control_tab_items(NXSControl *c,const NXSTabItem *items,uint32_t count,uint64_t selected)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_tab_items)?p->control_tab_items(c,items,count,selected):0;}
NXSTabState nxs_control_tab_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_tab_state)?p->control_tab_state(c):(NXSTabState){.size=sizeof(NXSTabState),.selected_index=-1};}
NXSRect nxs_control_tab_item_rect(NXSControl *c,uint64_t identifier)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_tab_item_rect)?p->control_tab_item_rect(c,identifier):(NXSRect){0};}

unsigned nxs_control_toolbar_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_toolbar_items)&&HAS_INPUT(p,control_toolbar_state)&&HAS_INPUT(p,control_toolbar_item_rect)?NXS_TOOLBAR_ITEMS:0;}
int nxs_control_toolbar_items(NXSControl *c,const NXSToolbarItem *items,uint32_t count,uint32_t mode,uint32_t size)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_toolbar_items)?p->control_toolbar_items(c,items,count,mode,size):0;}
NXSToolbarState nxs_control_toolbar_state(NXSControl *c)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_toolbar_state)?p->control_toolbar_state(c):(NXSToolbarState){.size=sizeof(NXSToolbarState),.highlighted=-1};}
NXSRect nxs_control_toolbar_item_rect(NXSControl *c,uint64_t identifier)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_toolbar_item_rect)?p->control_toolbar_item_rect(c,identifier):(NXSRect){0};}
NXSRect nxs_control_search_part(NXSControl *c,int part)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_search_part)?p->control_search_part(c,part):(NXSRect){0};}
NXSRect nxs_control_stepper_part(NXSControl *c,int direction)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_stepper_part)?p->control_stepper_part(c,direction):(NXSRect){0};}
NXSSize nxs_control_slider_minimum(NXSControl *c,int vertical)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_slider_minimum)?p->control_slider_minimum(c,vertical):(NXSSize){0};}
int nxs_control_text_index_at_point(NXSControl *c,double x,double y,uint64_t *index)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_index_at_point)?p->control_text_index_at_point(c,x,y,index):0;}
int nxs_control_text_placeholder(NXSControl *c,const char *value)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_text_placeholder)?p->control_text_placeholder(c,value):0;}
unsigned nxs_control_specialized_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_specialized_capabilities)?p->control_specialized_capabilities():0;}
int nxs_control_color_sync(NXSControl *c,const NXSColorModel *model)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_color_sync)?p->control_color_sync(c,model):0;}
int nxs_control_color_get(NXSControl *c,NXSColorModel *model)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_color_get)?p->control_color_get(c,model):0;}
int nxs_control_date_sync(NXSControl *c,const NXSDateModel *model)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_date_sync)?p->control_date_sync(c,model):0;}
int nxs_control_date_get(NXSControl *c,NXSDateModel *model)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_date_get)?p->control_date_get(c,model):0;}
unsigned nxs_control_color_panel_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_color_open)?NXS_COLOR_PANEL|(HAS_INPUT(p,control_color_lifecycle)?NXS_COLOR_PANEL_CLOSE_ACK:0):0;}
int nxs_control_color_open(NXSControl *c,int open)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_color_open)?p->control_color_open(c,open):0;}
int nxs_control_color_lifecycle(NXSControl *c,unsigned phase)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_color_lifecycle)?p->control_color_lifecycle(c,phase):0;}

unsigned nxs_native_ui_callback_source_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,event_source_callback)?1:0;}
NXSEventSource *nxs_native_ui_source_callback(int descriptor,NXSPump callback,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,event_source_callback)?p->event_source_callback(descriptor,callback,context):NULL;}
unsigned nxs_file_panel_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_create)&&HAS_INPUT(p,file_panel_configure)&&HAS_INPUT(p,file_panel_run)&&HAS_INPUT(p,file_panel_cancel)&&HAS_INPUT(p,file_panel_state)&&HAS_INPUT(p,file_panel_result)&&HAS_INPUT(p,file_panel_choice)&&HAS_INPUT(p,file_panel_destroy)?1|((HAS_INPUT(p,file_panel_parent_capabilities)&&p->file_panel_parent_capabilities())?2:0):0;}
NXSFilePanel * nxs_file_panel_create(int mode,NXSFileAllows filter,void *context)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_create)?p->file_panel_create(mode,filter,context):NULL;}
int nxs_file_panel_configure(NXSFilePanel *panel,const NXSFilePanelConfig *config)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_configure)?p->file_panel_configure(panel,config):0;}
int nxs_file_panel_run(NXSFilePanel *panel)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_run)?p->file_panel_run(panel):2;}
int nxs_file_panel_cancel(NXSFilePanel *panel)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_cancel)?p->file_panel_cancel(panel):0;}
NXSFilePanelState nxs_file_panel_state(NXSFilePanel *panel)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_state)?p->file_panel_state(panel):((NXSFilePanelState){.size=sizeof(NXSFilePanelState),.result=2});}
size_t nxs_file_panel_result(NXSFilePanel *panel,uint32_t index,char *buffer,size_t capacity)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_result)?p->file_panel_result(panel,index,buffer,capacity):0;}
int nxs_file_panel_choice(NXSFilePanel *panel,uint32_t index)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_choice)?p->file_panel_choice(panel,index):-1;}
int nxs_file_panel_destroy(NXSFilePanel *panel)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,file_panel_destroy)?p->file_panel_destroy(panel):0;}
unsigned nxs_control_auxiliary_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_auxiliary_capabilities)&&HAS_INPUT(p,control_auxiliary_activate)?p->control_auxiliary_capabilities():0;}
int nxs_control_auxiliary_activate(NXSControl *control,const char *token)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_auxiliary_activate)?p->control_auxiliary_activate(control,token):0;}
int nxs_control_auxiliary_parent(NXSControl *control,const char *handle)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_auxiliary_parent)?p->control_auxiliary_parent(control,handle):0;}

int nxs_menu_popup(NXSMenu *menu,double x,double y)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_popup)?p->menu_popup(menu,x,y):0;}
int nxs_menu_popup_choice(NXSMenu *menu,NXSRect button,int selected)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_popup_choice)?p->menu_popup_choice(menu,button,selected):0;}
int nxs_menu_auxiliary_parent(NXSMenu *menu,const char *parent)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_auxiliary_parent)?p->menu_auxiliary_parent(menu,parent):0;}
int nxs_menu_auxiliary_activate(NXSMenu *menu,const char *token)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,menu_auxiliary_activate)?p->menu_auxiliary_activate(menu,token):0;}

unsigned nxs_control_outline_capabilities(void)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_outline_items)?1:0;}
int nxs_control_outline_items(NXSControl *control,const NXSOutlineItem *items,uint32_t count)
{const NXSNativeUIAPI *p=nxs_native_ui_api();return HAS_INPUT(p,control_outline_items)?p->control_outline_items(control,items,count):0;}
