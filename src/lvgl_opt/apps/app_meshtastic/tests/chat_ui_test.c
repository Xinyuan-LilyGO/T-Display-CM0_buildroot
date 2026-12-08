#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include "../src/app_ui.c"
#include <src/indev/lv_indev_private.h>

static mesh_snapshot_t mock;
static mesh_config_t mock_config;
static uint32_t sent_to;
static unsigned sent_channel, sends;
static unsigned connects, stops, applies, announces;
static unsigned clear_calls;
static uint32_t cleared_peer, cleared_through;
static unsigned cleared_channel;
static bool mock_history_hold_save;
static uint32_t prepared_peer;
static unsigned download_cancels;
static mesh_config_t applied_config;
static mesh_map_download_snapshot_t mock_download;
static double download_bounds[4];
static unsigned download_min, download_max;
static bool has_saved_view;
static mesh_map_view_t saved_view;
static unsigned char frame[1232 * 1232 * 3], draw[1232 * 80 * 3];
void mesh_backend_config(mesh_backend_t * b, mesh_config_t * c) { (void)b; *c = mock_config; }
void mesh_backend_snapshot(mesh_backend_t * b, mesh_snapshot_t * s) { (void)b; *s = mock; }
void mesh_backend_prepare_peer(mesh_backend_t * b, uint32_t peer) { (void)b; prepared_peer=peer; }
void mesh_backend_mark_read(mesh_backend_t * b, uint32_t peer, unsigned channel, uint32_t through) {
    (void)b;
    for(size_t i=0; i<mock.message_count; ++i) {
        mesh_message_t * m=&mock.messages[i];
        if(m->delivery==MESH_RECEIVED && !m->read && m->sequence<=through && mesh_message_peer(m)==peer &&
           (peer!=MESH_BROADCAST_NODE || m->channel==channel)) { m->read=true; ++mock.revision; }
    }
}
bool mesh_backend_start(mesh_backend_t * b, const mesh_config_t * c) { (void)b; (void)c; ++connects; return true; }
bool mesh_backend_clear_chat(mesh_backend_t * b, uint32_t peer, unsigned channel, uint32_t through,
                             uint32_t generation, size_t * removed, size_t * pending) {
    (void)b; ++clear_calls; cleared_peer=peer; cleared_channel=channel; cleared_through=through;
    *removed=*pending=0;
    if(generation!=mock.history_generation) return false;
    size_t kept=0;
    for(size_t i=0;i<mock.message_count;++i) {
        mesh_message_t m=mock.messages[i];
        if(m.sequence<=through && mesh_message_peer(&m)==peer && (peer!=MESH_BROADCAST_NODE || m.channel==channel)) {
            if(m.delivery==MESH_QUEUED || m.delivery==MESH_WAITING_KEY) ++*pending;
            else { ++*removed; continue; }
        }
        mock.messages[kept++]=m;
    }
    memset(mock.messages+kept,0,(mock.message_count-kept)*sizeof(mock.messages[0]));
    mock.message_count=kept; ++mock.revision;
    if(*removed) ++mock.history_revision;
    if(!mock_history_hold_save) mock.history_saved_revision=mock.history_revision;
    return true;
}
void mesh_backend_stop(mesh_backend_t * b) { (void)b; mock.active = false; ++stops; ++mock.revision; }
bool mesh_backend_apply_config(mesh_backend_t * b, const mesh_config_t * c) {
    (void)b; applied_config=*c; ++applies; mock.config_status=MESH_CONFIG_VERIFYING; ++mock.revision; return true;
}
bool mesh_backend_announce(mesh_backend_t * b) { (void)b; ++announces; return true; }
bool mesh_backend_send_on_channel(mesh_backend_t * b, const char * text, uint32_t to, unsigned ch) {
    (void)b;
    if(!mock.active || !*text || strlen(text) > MESH_TEXT_MAX) return false;
    sent_to = to; sent_channel = ch; ++sends;
    mesh_message_t * m = &mock.messages[mock.message_count++];
    *m = (mesh_message_t){.from=mock.self,.to=to,.channel=ch,.timestamp=1795503600,.delivery=MESH_QUEUED};
    m->id = m->sequence = ++mock.message_sequence; snprintf(m->text,sizeof(m->text),"%s",text); ++mock.revision;
    return true;
}
bool mesh_map_view_load(const char * root, mesh_map_view_t * view) { (void)root; if(!has_saved_view) return false; *view=saved_view; return true; }
bool mesh_map_view_save(const char * root, const mesh_map_view_t * view) { (void)root; saved_view=*view; has_saved_view=true; return true; }
bool mesh_map_view_discover(const char * root, mesh_map_view_t * view) { (void)root; (void)view; return false; }
mesh_map_downloader_t * mesh_map_downloader_create(void) { return (mesh_map_downloader_t *)&mock_download; }
void mesh_map_downloader_destroy(mesh_map_downloader_t * d) { (void)d; }
void mesh_map_downloader_cancel(mesh_map_downloader_t * d) { (void)d; ++download_cancels; mock_download.cancelling=true; }
void mesh_map_downloader_snapshot(mesh_map_downloader_t * d, mesh_map_download_snapshot_t * s) { (void)d; *s=mock_download; }
bool mesh_map_downloader_start(mesh_map_downloader_t * d, const char * r, const char * s, unsigned a, unsigned z, double w, double b, double e, double n) {
    (void)d; (void)r; (void)s;
    download_min=a; download_max=z;
    download_bounds[0]=w; download_bounds[1]=b; download_bounds[2]=e; download_bounds[3]=n;
    mock_download.active=true; mock_download.cancelling=false; mock_download.total=121; strcpy(mock_download.message,"Downloading map tiles...");
    return true;
}
static void flush(lv_display_t * display, const lv_area_t * area, uint8_t * pixels) {
    int width = lv_display_get_horizontal_resolution(display), stride = area->x2 - area->x1 + 1;
    for(int y = area->y1; y <= area->y2; ++y) memcpy(frame + (y * width + area->x1) * 3, pixels + (y - area->y1) * stride * 3, (size_t)stride * 3);
    lv_display_flush_ready(display);
}
static void render(void) { lv_obj_update_layout(screen); for(int i = 0; i < 6; ++i) { lv_tick_inc(40); lv_timer_handler(); } }
static void capture(const char * name, lv_display_t * display) {
    int w = lv_display_get_horizontal_resolution(display), h = lv_display_get_vertical_resolution(display);
    FILE * f = fopen(name, "wb"); assert(f); fprintf(f, "P6\n%d %d\n255\n", w, h);
    for(int i = 0; i < w*h; ++i) { fputc(frame[i*3+2],f); fputc(frame[i*3+1],f); fputc(frame[i*3],f); } fclose(f);
}
static bool contains_text(lv_obj_t * parent, const char * text) {
    if(lv_obj_check_type(parent, &lv_label_class) && strstr(lv_label_get_text(parent), text)) return true;
    for(uint32_t i=0;i<lv_obj_get_child_count(parent);++i) if(contains_text(lv_obj_get_child(parent,(int32_t)i),text)) return true;
    return false;
}
static void check_navigation(void) {
    lv_area_t page, tabs;
    lv_obj_get_coords(pages[0],&page); lv_obj_get_coords(tabbar,&tabs);
    assert(lv_obj_get_scroll_y(pages[0]) == 0);
    if(layout_wide) assert(tabs.x2 < page.x1);
    else assert(tabs.y1 > page.y2);
    assert(!lv_obj_is_hidden(tabbar));
}
static void check_controls(void) {
    lv_area_t page, tabs, send, log;
    lv_obj_get_coords(pages[0],&page); lv_obj_get_coords(tabbar,&tabs); lv_obj_get_coords(send_button,&send); lv_obj_get_coords(log_list,&log);
    assert(lv_obj_get_scroll_y(pages[0]) == 0);
    assert(send.x1 >= page.x1 && send.x2 <= page.x2 && send.y1 >= page.y1 && send.y2 <= page.y2);
    assert(log.y2 < send.y2 && log.y1 >= page.y1);
    if(layout_wide) assert(tabs.x2 < page.x1);
    else assert(tabs.y1 > page.y2);
    if(!lv_obj_is_hidden(keyboard)) {
        lv_area_t keys; lv_obj_get_coords(keyboard,&keys); assert(tabs.y2 < keys.y1);
    }
}
static void received(uint32_t peer, uint32_t to, unsigned ch, const char * text) {
    assert(mock.message_count < MESH_MESSAGES_MAX);
    mesh_message_t * m = &mock.messages[mock.message_count++];
    *m = (mesh_message_t){.from=peer,.to=to,.channel=ch,.timestamp=1795503600,.delivery=MESH_RECEIVED};
    m->id = m->sequence = ++mock.message_sequence; snprintf(m->text,sizeof(m->text),"%s",text); ++mock.revision;
}
static unsigned deleted_widgets;
static void count_deleted(lv_event_t * e) { (void)e; ++deleted_widgets; }
static void watch_first_child(lv_obj_t * list) {
    deleted_widgets = 0;
    assert(lv_obj_get_child_count(list));
    lv_obj_add_event_cb(lv_obj_get_child(list,0),count_deleted,LV_EVENT_DELETE,NULL);
}
static void check_inside(lv_obj_t * obj, lv_obj_t * parent) {
    lv_area_t a,b; lv_obj_get_coords(obj,&a); lv_obj_get_coords(parent,&b);
    if(!(a.x1>=b.x1 && a.y1>=b.y1 && a.x2<=b.x2 && a.y2<=b.y2))
        fprintf(stderr,"bounds %s: %ld,%ld %ld,%ld in %ld,%ld %ld,%ld\n",obj==announce_button?"announce":obj==node_message_button?"DM":obj==contact_search?"contact search":"detail body",(long)a.x1,(long)a.y1,(long)a.x2,(long)a.y2,(long)b.x1,(long)b.y1,(long)b.x2,(long)b.y2);
    assert(a.x1>=b.x1 && a.y1>=b.y1 && a.x2<=b.x2 && a.y2<=b.y2);
}
static void edit_text(lv_obj_t * obj, const char * text) {
    lv_textarea_set_text(obj,text);
    /* Simulate the change event from user typing, including deleting the last character. */
    lv_obj_send_event(obj,LV_EVENT_VALUE_CHANGED,NULL);
}
static void review_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock));
    mock.self=0x12345678; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1; mock.primary_channel=3;
    mock.channels[3].enabled=true; strcpy(mock.channels[3].name,"LongFast");
    mock.node_count=8;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="My device",.short_name="ME",.battery=101};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Shenzhen South",.short_name="3b6e",.battery=85,.voltage=4.06f,
        .last_heard=1795503600,.channel=3,.has_hops=true,.hops_away=1,.has_rssi=true,.rssi=-82,.has_snr=true,.snr=7.5f,
        .position=true,.latitude=225435000,.longitude=1140579000};
    for(unsigned i=2;i<8;++i) {
        mock.nodes[i]=(mesh_node_t){.id=0x23450000+i,.battery=-1,.role=2,.channel=3};
        snprintf(mock.nodes[i].name,sizeof(mock.nodes[i].name),"Relay %u",i);
        snprintf(mock.nodes[i].short_name,sizeof(mock.nodes[i].short_name),"R%u",i);
    }
    mock.nodes[3].via_mqtt=true;
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    show_chat_section(CHAT_DIRECT); render();
    assert(lv_obj_get_child_count(conversation_list)==7 && contains_text(chat_list_title,"Contacts (7)"));
    assert(!contains_text(conversation_list,"My device"));
    capture("chat-contacts-portrait.ppm",display);
    /* A discovered node can be contacted without a previous message or a detour through Nodes. */
    lv_textarea_set_text(contact_search,"SOUTH"); render(); assert(lv_obj_get_child_count(conversation_list)==1);
    lv_textarea_set_text(contact_search,"!af903b6e"); render(); assert(lv_obj_get_child_count(conversation_list)==1);
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(conversation_list,0),0),LV_EVENT_CLICKED,NULL); render();
    assert(active_chat>=0 && chats[active_chat].peer==0xaf903b6e && lv_tabview_get_tab_active(tabview)==0);
    assert(contains_text(chat_title,"Shenzhen South") && lv_obj_has_state(send_button,LV_STATE_DISABLED));
    lv_textarea_set_text(input,"Contact draft"); render(); assert(!lv_obj_has_state(send_button,LV_STATE_DISABLED));
    char long_text[229]; for(unsigned i=0;i<76;++i) memcpy(long_text+i*3,"\xe4\xbd\xa0",3); long_text[228]=0;
    lv_textarea_set_text(input,long_text); render(); assert(lv_obj_has_state(send_button,LV_STATE_DISABLED));
    edit_text(input,""); render(); assert(lv_obj_has_state(send_button,LV_STATE_DISABLED));
    chats_back(NULL); render(); assert(!strcmp(lv_textarea_get_text(contact_search),"!af903b6e"));
    lv_textarea_set_text(contact_search,"no such contact"); render(); assert(contains_text(conversation_list,"No matching contacts"));
    edit_text(contact_search,""); render();
    watch_first_child(conversation_list); mock.nodes[1].battery=84; ++mock.revision; render(); assert(deleted_widgets==0);
    mock.active=false; ++mock.revision; render(); assert(deleted_widgets==0);
    mock.active=true; ++mock.revision; render(); assert(deleted_widgets==0);
    /* Hidden lists update on return, while node telemetry must not rebuild chat rows. */
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render();
    strcpy(mock.nodes[1].name,"Shenzhen South Gate"); ++mock.revision; render(); assert(deleted_widgets==0);
    lv_tabview_set_active(tabview,0,LV_ANIM_OFF); render(); assert(deleted_widgets==1 && contains_text(conversation_list,"South Gate"));
    lv_display_set_resolution(display,1232,568); render(); check_navigation(); capture("chat-contacts-landscape.ppm",display);
    /* A tab click arriving during rotation must win over restoring the old tab. */
    lv_display_set_resolution(display,568,1168);
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,1),LV_EVENT_CLICKED,NULL); render();
    capture("nodes-portrait.ppm",display);
    lv_obj_send_event(lv_obj_get_child(node_list,1),LV_EVENT_CLICKED,NULL); render();
    assert(selected_node==0xaf903b6e && lv_tabview_get_tab_active(tabview)==1);
    assert(!strcmp(lv_label_get_text(node_values[NODE_RSSI]),"-82 dBm") && contains_text(node_values[NODE_BATTERY],"84%"));
    assert(lv_obj_is_hidden(node_section_bodies[NODE_MORE]) && lv_obj_is_hidden(node_section_bodies[NODE_POSITION]));
    assert(lv_obj_get_scroll_bottom(node_detail_body)<=0 && contains_text(node_detail_hint,"Last heard:"));
    capture("node-detail-portrait.ppm",display);
    lv_obj_send_event(lv_obj_get_child(node_section_buttons[NODE_MORE],0),LV_EVENT_CLICKED,NULL); render();
    assert(!lv_obj_is_hidden(node_section_bodies[NODE_MORE]));
    capture("node-detail-expanded-portrait.ppm",display);
    lv_obj_send_event(node_section_buttons[NODE_POSITION],LV_EVENT_CLICKED,NULL); render();
    assert(lv_obj_is_hidden(node_section_bodies[NODE_MORE]) && !lv_obj_is_hidden(node_section_bodies[NODE_POSITION]));
    assert(contains_text(node_values[NODE_LAT],"22.543500"));
    capture("node-detail-position-portrait.ppm",display);
    lv_obj_send_event(node_section_buttons[NODE_POSITION],LV_EVENT_CLICKED,NULL); render();
    assert(lv_obj_is_hidden(node_section_bodies[NODE_POSITION]));
    const int sizes[][2]={{1232,568},{480,320},{320,480}};
    for(unsigned i=0;i<3;++i) {
        lv_display_set_resolution(display,sizes[i][0],sizes[i][1]); render(); check_navigation();
        check_inside(node_message_button,pages[1]); check_inside(node_detail_body,pages[1]);
        if(i==0) capture("node-detail-landscape.ppm",display);
    }
    lv_obj_send_event(node_section_buttons[NODE_MORE],LV_EVENT_CLICKED,NULL); render();
    lv_obj_scroll_to_y(node_detail_body,120,LV_ANIM_OFF); render(); int32_t detail_y=lv_obj_get_scroll_y(node_detail_body); assert(detail_y>0);
    mesh_node_t swap=mock.nodes[1]; mock.nodes[1]=mock.nodes[7]; mock.nodes[7]=swap;
    mock.nodes[7].voltage=3.98f; ++mock.revision; render();
    assert(!strcmp(lv_label_get_text(node_values[NODE_ID]),"!af903b6e") && contains_text(node_values[NODE_VOLTAGE],"3.98"));
    assert(lv_obj_get_scroll_y(node_detail_body)==detail_y);
    assert(!lv_obj_is_hidden(node_section_bodies[NODE_MORE]));
    mock.active=false; ++mock.revision; render(); assert(contains_text(node_detail_hint,"Disconnected"));
    mock.active=true; mock.node_count=7; ++mock.revision; render();
    assert(contains_text(node_detail_hint,"not in the current device list") && lv_obj_is_hidden(node_message_button));
    assert(!strcmp(lv_label_get_text(node_values[NODE_RSSI]),"--"));
    mock.node_count=8; ++mock.revision; render(); assert(!lv_obj_is_hidden(node_message_button));
    nodes_back(NULL); render();
    lv_textarea_set_text(node_search,"Relay"); render(); lv_obj_scroll_to_y(node_list,140,LV_ANIM_OFF); render();
    int32_t node_y=lv_obj_get_scroll_y(node_list); assert(node_y>0);
    lv_obj_send_event(lv_obj_get_child(node_list,1),LV_EVENT_CLICKED,NULL); render();
    assert(lv_tabview_get_tab_active(tabview)==1 && selected_node!=0xaf903b6e);
    assert(lv_obj_is_hidden(node_section_bodies[NODE_MORE]) && lv_obj_is_hidden(node_section_bodies[NODE_POSITION]));
    assert(!strcmp(lv_label_get_text(node_values[NODE_BATTERY]),"Unknown") && !strcmp(lv_label_get_text(node_values[NODE_LAT]),"--"));
    nodes_back(NULL); render(); assert(lv_obj_get_scroll_y(node_list)==node_y && !strcmp(lv_textarea_get_text(node_search),"Relay"));
    edit_text(node_search,""); render();
    lv_obj_send_event(lv_obj_get_child(node_list,0),LV_EVENT_CLICKED,NULL); render();
    assert(selected_node==mock.self && lv_obj_is_hidden(node_message_button));
    nodes_back(NULL); lv_display_set_resolution(display,1232,568); render(); capture("nodes-landscape.ppm",display);
    /* A keyboard from either search closes when selecting a result or changing tabs. */
    lv_display_set_resolution(display,480,320); render();
    lv_obj_send_event(node_search,LV_EVENT_CLICKED,NULL); render(); check_navigation(); check_inside(node_search,pages[1]);
    assert(lv_obj_is_hidden(node_heading) && lv_obj_get_height(node_list)>24);
    lv_obj_send_event(lv_obj_get_child(node_list,0),LV_EVENT_CLICKED,NULL); render(); assert(lv_obj_is_hidden(keyboard));
    lv_tabview_set_active(tabview,0,LV_ANIM_OFF); show_chat_section(CHAT_DIRECT); render();
    lv_obj_send_event(contact_search,LV_EVENT_CLICKED,NULL); render(); check_navigation(); check_inside(contact_search,pages[0]);
    assert(lv_obj_get_height(conversation_list)>24);
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,1),LV_EVENT_CLICKED,NULL); render(); assert(lv_obj_is_hidden(keyboard));
    /* Read receipts follow what is visible, including manual scrolling and deferred refreshes. */
    for(unsigned i=0;i<18;++i) received(0xaf903b6e,mock.self,0,"A long conversation to check scrolling and unread messages.");
    render(); int alice=ensure_chat(0xaf903b6e,0); open_chat(alice); render();
    assert(mesh_chat_unread(&chats[alice],&state)==0);
    lv_obj_scroll_to_y(log_list,0,LV_ANIM_OFF); render(); assert(lv_obj_get_scroll_bottom(log_list)>24);
    watch_first_child(log_list);
    received(mock.nodes[2].id,mock.self,0,"Message for a different contact."); render(); assert(deleted_widgets==0);
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render();
    received(0xaf903b6e,mock.self,0,"Not yet seen at the bottom."); render();
    assert(deleted_widgets==0 && mesh_chat_unread(&chats[alice],&state)==1);
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,0),LV_EVENT_CLICKED,NULL); render();
    assert(deleted_widgets==1 && mesh_chat_unread(&chats[alice],&state)==1 && lv_obj_get_scroll_y(log_list)==0);
    lv_obj_scroll_to_y(log_list,LV_COORD_MAX,LV_ANIM_OFF); render(); assert(mesh_chat_unread(&chats[alice],&state)==0);
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render(); received(0xaf903b6e,mock.self,0,"Follow the bottom on return."); render();
    assert(mesh_chat_unread(&chats[alice],&state)==1);
    lv_tabview_set_active(tabview,0,LV_ANIM_OFF); render();
    assert(mesh_chat_unread(&chats[alice],&state)==0 && lv_obj_get_scroll_bottom(log_list)<24);
    app_ui_destroy();
}
static void test_mkdir(const char * path) {
#ifdef _WIN32
    _mkdir(path);
#else
    mkdir(path,0700);
#endif
}
static void test_tile(unsigned zoom, unsigned x, unsigned y, bool create) {
    char path[128];
    test_mkdir("map-ui-fixture"); snprintf(path,sizeof(path),"map-ui-fixture/%u",zoom); test_mkdir(path);
    snprintf(path,sizeof(path),"map-ui-fixture/%u/%u",zoom,x); test_mkdir(path);
    snprintf(path,sizeof(path),"map-ui-fixture/%u/%u/%u.png",zoom,x,y);
    if(!create) { remove(path); return; }
    FILE * source=fopen(TEST_TILE_PATH,"rb"), * target=fopen(path,"wb"); assert(source && target);
    unsigned char bytes[4096]; size_t n;
    while((n=fread(bytes,1,sizeof(bytes),source))!=0) assert(fwrite(bytes,1,n,target)==n);
    fclose(source); assert(fclose(target)==0);
}
static void map_pinch_case(lv_display_t * display, bool zoom_in) {
    (void)display;
    unsigned before = map_zoom;
    map_capture_center();
    double lat = map_center_lat, lon = map_center_lon;
    assert(app_ui_map_pinch_begin());
    app_ui_map_pinch_update(zoom_in ? 2.0 : 0.5);
    assert(map_pinching && lv_obj_get_scroll_dir(map_surface) == LV_DIR_NONE);
    app_ui_map_pinch_end(true); render();
    assert(!map_pinching && lv_obj_get_scroll_dir(map_surface) == LV_DIR_ALL);
    assert(map_zoom == (unsigned)((int)before + (zoom_in ? 1 : -1)) && map_tile_count > 0);
    assert(fabs(map_center_lon-lon)<0.4 && fabs(map_center_lat-lat)<0.4);
    assert(lv_tabview_get_tab_active(tabview)==2 && lv_obj_get_scroll_y(pages[2])==0);
}
static void map_cases(lv_display_t * display) {
    char builtin[256]; snprintf(builtin,sizeof(builtin),"%s",map_builtin_root); map_builtin_root[0]=0;
    memset(&mock,0,sizeof(mock)); memset(&mock_download,0,sizeof(mock_download)); has_saved_view=false;
    mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    assert(lv_dropdown_get_selected(map_download_scope)==3);
    snprintf(map_root,sizeof(map_root),"map-ui-fixture");
    snprintf(map_download_root,sizeof(map_download_root),"map-ui-fixture");
    snprintf(map_source_root,sizeof(map_source_root),"map-ui-fixture");
    test_tile(5,16,16,false);
    for(unsigned x=0;x<4;++x) for(unsigned y=0;y<4;++y) test_tile(2,x,y,false);
    test_tile(10,512,512,true);
    map_center_valid=true; map_center_lat=map_center_lon=0; map_zoom=10; map_recenter_requested=true;
    lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render_map(); render();
    assert(map_tile_count==1);
    watch_first_child(map_surface);
    lv_obj_send_event(map_zoom_out,LV_EVENT_CLICKED,NULL); render();
    if(map_zoom!=10 || deleted_widgets || !contains_text(map_status,"No lower zoom downloaded"))
        fprintf(stderr,"zoom=%u deleted=%u status=%s builtin=%s\n",map_zoom,deleted_widgets,lv_label_get_text(map_status),map_builtin_root);
    assert(map_zoom==10 && deleted_widgets==0 && contains_text(map_status,"No lower zoom downloaded"));
    test_tile(5,16,16,true);
    lv_obj_send_event(map_zoom_out,LV_EVENT_CLICKED,NULL); render();
    assert(map_zoom==9 && map_tile_count>1 && contains_text(map_status,"Enlarged Z5"));
    lv_obj_send_event(map_zoom_in,LV_EVENT_CLICKED,NULL); render();
    assert(map_zoom==10 && map_tiles_mask && map_tile_levels[(512-map_base_y)*map_columns+512-map_base_x]==10);
    lv_obj_send_event(map_zoom_in,LV_EVENT_CLICKED,NULL); render(); assert(map_zoom==11 && contains_text(map_status,"Enlarged Z5"));
    map_set_zoom(5); render();
    double lon=map_center_lon;
    for(unsigned i=0;i<4;++i) {
        int base=map_base_x;
        lv_obj_scroll_to_x(map_surface,lv_obj_get_scroll_x(map_surface)+256,LV_ANIM_OFF); render();
        assert(map_base_x==base+1 && !map_pan_pending);
    }
    assert(fabs(map_center_lon-lon-45.0)<0.1); // New grid after each drag, not one fixed canvas.
    map_center_lon=179; map_center_lat=0; map_recenter_requested=true; render_map(); render();
    lv_obj_scroll_to_x(map_surface,lv_obj_get_scroll_x(map_surface)+128,LV_ANIM_OFF); render();
    assert(map_center_lon< -170 && map_center_lon>=-180);
    watch_first_child(map_surface); lv_tabview_set_active(tabview,0,LV_ANIM_OFF); render();
    mock.node_count=1; mock.nodes[0]=(mesh_node_t){.id=42,.position=true,.latitude=10000000,.longitude=10000000}; ++mock.revision; render();
    assert(deleted_widgets==0 && map_dirty);
    lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render(); assert(deleted_widgets==1 && !map_dirty);
    for(unsigned x=0;x<4;++x) for(unsigned y=0;y<4;++y) test_tile(2,x,y,true);
    lv_dropdown_set_selected(map_download_scope,3); map_download_clicked(NULL); render();
    assert(download_min==2 && download_max==5 && download_bounds[0]==-180 && download_bounds[2]==180);
    assert(download_bounds[1]<-85 && download_bounds[3]>85 && map_zoom==2 && map_center_valid);
    assert(map_tile_count>0 && map_tile_count<=25 && map_file_exists("map-ui-fixture/10/512/512.png"));
    assert(saved_view.scope==3 && saved_view.zoom==2);
    mock_download.total=1360; mock_download.cached=16; mock_download.completed=16; lv_tick_inc(2100); render();
    assert(contains_text(map_download_status,"16/1360 ready"));
    watch_first_child(map_surface);
    mock_download.cached=80; mock_download.completed=80; lv_tick_inc(2100); render();
    assert(deleted_widgets==0); // New files at other zoom levels do not rebuild this view.
    mock_download.active=false; render();
    lv_obj_send_event(map_zoom_out,LV_EVENT_CLICKED,NULL); render(); assert(map_zoom==2);
    map_center_lon=179; map_center_lat=0; map_recenter_requested=true;
    mock.nodes[0].latitude=0; mock.nodes[0].longitude=1750000000; ++mock.revision; render_map(); render();
    lv_obj_t * marker=lv_obj_get_child(lv_obj_get_child(map_surface,0),-1);
    assert(lv_obj_check_type(marker,&lv_button_class));
    lv_area_t marker_area, map_area; lv_obj_get_coords(marker,&marker_area); lv_obj_get_coords(map_surface,&map_area);
    assert(marker_area.x1>=map_area.x1 && marker_area.x2<=map_area.x2); // Near the date line, stay next to the visible node position.
    lv_display_set_resolution(display,1232,568); render(); assert(map_tile_count>0 && !map_dirty);
    app_ui_destroy();
    app_ui_create((mesh_backend_t *)&mock); render();
    assert(map_zoom==2 && lv_dropdown_get_selected(map_download_scope)==3 && map_center_valid);
    app_ui_destroy();
    test_tile(10,512,512,false); test_tile(5,16,16,false);
    for(unsigned x=0;x<4;++x) for(unsigned y=0;y<4;++y) test_tile(2,x,y,false);
    snprintf(map_builtin_root,sizeof(map_builtin_root),"%s",builtin);
    /* A fresh offline installation displays real bundled tiles without starting a download. */
    memset(&mock_download,0,sizeof(mock_download)); mock.node_count=0; mock.active=mock.config_ready=false; ++mock.revision;
    has_saved_view=true; saved_view=(mesh_map_view_t){20,10,12,3};
    app_ui_create((mesh_backend_t *)&mock); lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
    assert(map_zoom==12 && map_tile_count>0 && !mock_download.active && contains_text(map_status,"Enlarged Z2"));
    map_set_zoom(2); render();
    lv_display_set_resolution(display,568,1168); render(); capture("map-world-portrait.ppm",display);
    double center_lat=map_center_lat, center_lon=map_center_lon;
    lv_obj_send_event(map_zoom_in,LV_EVENT_CLICKED,NULL); render();
    assert(map_zoom==3 && map_tile_count>0 && contains_text(map_status,"Enlarged Z2"));
    assert(fabs(map_center_lat-center_lat)<0.4 && fabs(map_center_lon-center_lon)<0.4);
    capture("map-zoom-portrait.ppm",display);
    map_pinch_case(display,true); map_pinch_case(display,false);
    lv_display_set_resolution(display,1232,568); render(); capture("map-world-landscape.ppm",display);
    map_pinch_case(display,true); map_pinch_case(display,false);
    capture("map-zoom-landscape.ppm",display);
    map_set_zoom(18); render(); assert(map_tile_count>0 && contains_text(map_status,"Enlarged Z2"));
    lv_obj_send_event(map_zoom_in,LV_EVENT_CLICKED,NULL); render(); assert(map_zoom==18);
    map_set_zoom(3); render();
    app_ui_destroy(); app_ui_create((mesh_backend_t *)&mock); lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
    assert(map_zoom==3 && map_tile_count>0);
    app_ui_destroy();
}
static void check_settings_layout(void) {
    if(lv_tabview_get_tab_active(tabview)!=3) {
        fprintf(stderr,"settings active=%u section=%d size=%ldx%ld keyboard=%d\n",
            (unsigned)lv_tabview_get_tab_active(tabview),settings_section,(long)lv_obj_get_width(screen),(long)lv_obj_get_height(screen),
            !lv_obj_is_hidden(keyboard));
        capture("settings-navigation-failure.ppm",lv_obj_get_display(screen));
    }
    assert(lv_tabview_get_tab_active(tabview)==3);
    lv_area_t page, tabs; lv_obj_get_coords(pages[3],&page); lv_obj_get_coords(tabbar,&tabs);
    assert(lv_obj_get_scroll_y(pages[3])==0 && !lv_obj_is_hidden(tabbar));
    if(layout_wide) assert(tabs.x2<page.x1); else assert(tabs.y1>page.y2);
    check_inside(settings_content,pages[3]); assert(lv_obj_get_height(settings_content)>24);
    if(!lv_obj_is_hidden(settings_footer)) check_inside(start_button,pages[3]);
    if(settings_section>=0) check_inside(settings_back,pages[3]);
}
static void settings_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.active=mock.config_ready=true;
    mock.revision=mock.config_revision=1;
    strcpy(mock_config.name,"LILYGO CM0"); strcpy(mock_config.short_name,"CM01");
    strcpy(mock_config.channel,"LongFast"); strcpy(mock_config.key,"AQ==");
    strcpy(mock.connection_detail,"TCP connected in 12 ms; settings synced in 28 ms");
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock);
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,3),LV_EVENT_CLICKED,NULL); render();
    assert(contains_text(lv_tabview_get_tab_button(tabview,3),"Settings"));
    assert(settings_section==-1 && !lv_obj_is_hidden(settings_home) && lv_obj_is_hidden(settings_back));
    assert(contains_text(settings_summaries[SETTINGS_DEVICE],"CM01"));
    assert(contains_text(device_name_label,"LILYGO CM0") && contains_text(identity,"!12345678"));
    lv_obj_send_event(device_avatar,LV_EVENT_CLICKED,NULL); render();
    assert(!lv_obj_is_hidden(activity_popup));
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(activity_popup,-1),0),LV_EVENT_CLICKED,NULL); render();
    assert(settings_section==SETTINGS_DEVICE && lv_tabview_get_tab_active(tabview)==3 && lv_obj_is_hidden(activity_popup));
    settings_back_clicked(NULL); render();
    capture("settings-home-portrait.ppm",display);
    const int sizes[][2]={{568,1168},{1232,568},{320,480},{480,320}};
    const char * orientations[]={"portrait","landscape","small-portrait","small-landscape"};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render(); check_settings_layout();
        char filename[80]; snprintf(filename,sizeof(filename),"settings-home-%s.ppm",orientations[s]); capture(filename,display);
        for(int section=0;section<SETTINGS_COUNT;++section) {
            lv_obj_send_event(lv_obj_get_child(settings_entries[section],0),LV_EVENT_CLICKED,NULL); render();
            assert(settings_section==section && lv_obj_is_hidden(settings_home));
            for(int j=0;j<SETTINGS_COUNT;++j) assert(lv_obj_is_hidden(settings_sections[j])==(section!=j));
            check_settings_layout();
            lv_obj_scroll_to_y(settings_sections[section],LV_COORD_MAX,LV_ANIM_OFF); render(); check_settings_layout();
            lv_obj_scroll_to_y(settings_sections[section],0,LV_ANIM_OFF); render();
            snprintf(filename,sizeof(filename),"settings-%d-%s.ppm",section,orientations[s]); capture(filename,display);
            if(section==SETTINGS_DEVICE) {
                lv_obj_send_event(node_name,LV_EVENT_CLICKED,NULL); edit_text(node_name,"Trail station"); render();
                assert(contains_text(device_name_label,"LILYGO CM0")); // Header details use device values until readback.
                check_settings_layout(); assert(!lv_obj_is_hidden(keyboard));
                /* Tab clicks and the in-page back control both dismiss the keyboard. */
                lv_obj_send_event(lv_tabview_get_tab_button(tabview,1),LV_EVENT_CLICKED,NULL); render();
                if(!lv_obj_is_hidden(keyboard)) {
                    fprintf(stderr,"settings keyboard remained open at size %u, active tab %u\n",s,(unsigned)lv_tabview_get_tab_active(tabview));
                    capture("settings-keyboard-failure.ppm",display);
                }
                assert(lv_obj_is_hidden(keyboard));
                lv_obj_send_event(lv_tabview_get_tab_button(tabview,3),LV_EVENT_CLICKED,NULL); render();
                assert(settings_section==SETTINGS_DEVICE && !strcmp(lv_textarea_get_text(node_name),"Trail station"));
                lv_obj_send_event(node_name,LV_EVENT_CLICKED,NULL); render();
                if(s==0) capture("settings-keyboard-portrait.ppm",display);
            }
            lv_obj_send_event(settings_back,LV_EVENT_CLICKED,NULL); render(); check_settings_layout();
            assert(settings_section==-1 && lv_obj_is_hidden(keyboard));
        }
        assert(radio_dirty && contains_text(radio_save_status,"Unsaved changes"));
    }
    /* Editing another category must not discard the identity draft. Apply submits both. */
    show_settings(SETTINGS_CHANNEL); edit_text(channel,"Team"); show_settings(-1); render();
    unsigned before_apply=applies;
    lv_obj_send_event(start_button,LV_EVENT_CLICKED,NULL); render();
    assert(applies==before_apply+1 && !strcmp(applied_config.name,"Trail station") && !strcmp(applied_config.channel,"Team"));
    assert(contains_text(radio_save_status,"readback") && lv_obj_has_state(start_button,LV_STATE_DISABLED));
    assert(lv_obj_has_state(node_name,LV_STATE_DISABLED));
    mock_config=applied_config; mock.config_status=MESH_CONFIG_VERIFIED; ++mock.config_revision; ++mock.revision; render();
    assert(contains_text(radio_save_status,"saved and verified") && !lv_obj_has_state(start_button,LV_STATE_DISABLED));
    assert(contains_text(device_name_label,"Trail station"));
    /* Connect is a connection action even when another settings page has invalid draft text. */
    edit_text(frequency_offset,"-"); mock.active=mock.config_ready=false; mock.config_status=MESH_CONFIG_IDLE; ++mock.revision;
    show_settings(SETTINGS_CONNECTION); render(); unsigned before_connect=connects; before_apply=applies;
    lv_obj_send_event(connect_button,LV_EVENT_CLICKED,NULL); render();
    assert(connects==before_connect+1 && applies==before_apply && radio_dirty);
    assert(!strcmp(lv_textarea_get_text(frequency_offset),"-"));
    lv_obj_send_event(start_button,LV_EVENT_CLICKED,NULL); render(); assert(connects==before_connect+2 && applies==before_apply);
    app_ui_destroy();
}
static lv_indev_data_t header_pointer_data;
static void header_pointer_read(lv_indev_t * indev, lv_indev_data_t * data) { (void)indev; *data=header_pointer_data; }
static void header_click_at(lv_indev_t * pointer, int x, int y) {
    header_pointer_data.point=(lv_point_t){x,y}; header_pointer_data.state=LV_INDEV_STATE_PRESSED;
    lv_tick_inc(30); lv_indev_read(pointer);
    header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(30); lv_indev_read(pointer); render();
}
static void header_click(lv_indev_t * pointer, lv_obj_t * obj) {
    lv_area_t area; lv_obj_get_coords(obj,&area);
    header_click_at(pointer,(area.x1+area.x2)/2,(area.y1+area.y2)/2);
}
static void dropdown_touch_read(lv_indev_t * indev, lv_indev_data_t * data) {
    *data=header_pointer_data;
#if LV_USE_GESTURE_RECOGNITION
    lv_indev_touch_data_t contact={.id=0,.point=data->point,.state=data->state,.timestamp=lv_tick_get()};
    lv_indev_gesture_recognizers_update(indev,&contact,1);
    lv_indev_gesture_recognizers_set_data(indev,data);
#else
    (void)indev;
#endif
}
static void navigation_tap(lv_indev_t * pointer, lv_obj_t * obj, int dx, int dy) {
    lv_obj_update_layout(screen);
    lv_area_t area; lv_obj_get_coords(obj,&area);
    header_pointer_data=(lv_indev_data_t){.point={(area.x1+area.x2)/2,(area.y1+area.y2)/2},.state=LV_INDEV_STATE_PRESSED};
    lv_tick_inc(20); lv_indev_read(pointer);
    header_pointer_data.point.x+=dx; header_pointer_data.point.y+=dy;
    lv_tick_inc(20); lv_indev_read(pointer);
    header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(20); lv_indev_read(pointer);
}
static void check_active_page(unsigned tab) {
    assert(lv_tabview_get_tab_active(tabview)==tab);
    lv_area_t page,content;
    lv_obj_get_coords(pages[tab],&page);
    lv_obj_get_content_coords(lv_tabview_get_content(tabview),&content);
    assert(abs(page.x1-content.x1)<=1 && abs(page.y1-content.y1)<=1);
    assert(abs(page.x2-content.x2)<=1 && abs(page.y2-content.y2)<=1);
    for(unsigned i=0;i<4;++i)
        assert(lv_obj_has_state(lv_tabview_get_tab_button(tabview,(int32_t)i),LV_STATE_CHECKED)==(i==tab));
}
static void press_control(lv_indev_t * pointer, lv_obj_t * obj) {
    lv_area_t area; lv_obj_get_coords(obj,&area);
    header_pointer_data=(lv_indev_data_t){.point={(area.x1+area.x2)/2,(area.y1+area.y2)/2},.state=LV_INDEV_STATE_PRESSED};
    lv_tick_inc(20); lv_indev_read(pointer);
    assert(object_within(pointer->pointer.act_obj,obj));
}
static void release_control(lv_indev_t * pointer) {
    header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(20); lv_indev_read(pointer);
}
static void click_refresh_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); memset(&mock_download,0,sizeof(mock_download)); has_saved_view=false;
    mock.self=0x12345678; mock.active=mock.config_ready=true; mock.primary_channel=3;
    mock.revision=mock.config_revision=1; mock.channels[3].enabled=true;
    strcpy(mock.channels[3].name,"LongFast");
    mock.node_count=3;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="Local",.short_name="ME",.position=true};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Trail team",.short_name="3b6e",.battery=85};
    mock.nodes[2]=(mesh_node_t){.id=0x87654321,.name="Hill station",.short_name="4321",.battery=70};
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,dropdown_touch_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    app_ui_create((mesh_backend_t *)&mock); render();
    const int sizes[][2]={{568,1232},{1232,568},{320,480},{480,320}};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        header_click(pointer,lv_tabview_get_tab_button(tabview,1));
        edit_text(node_search,"Trail"); render();
        assert(lv_obj_get_child_count(node_list)==1);
        lv_obj_t * card=lv_obj_get_child(node_list,0);
        lv_obj_t * target=s%2 ? lv_obj_get_child(card,0) : card;
        watch_first_child(node_list); press_control(pointer,target);
        /* No movement: a telemetry refresh must not cancel the held node. */
        --mock.nodes[1].battery; ++mock.nodes[1].last_heard; ++mock.revision;
        refresh(NULL); render(); release_control(pointer); render();
        assert(selected_node==0xaf903b6e && deleted_widgets==0); check_active_page(1);
        assert(!lv_obj_is_hidden(node_detail_page));
        for(unsigned section=0;section<NODE_SECTIONS;++section) {
            lv_obj_scroll_to_view_recursive(node_section_buttons[section],LV_ANIM_OFF); render();
            header_click(pointer,node_section_buttons[section]);
            assert(!lv_obj_is_hidden(node_section_bodies[section])); check_active_page(1);
            lv_obj_scroll_to_view_recursive(node_section_buttons[section],LV_ANIM_OFF); render();
            header_click(pointer,node_section_buttons[section]);
            assert(lv_obj_is_hidden(node_section_bodies[section]));
        }
        header_click(pointer,node_message_button);
        assert(active_chat>=0 && chats[active_chat].peer==0xaf903b6e); check_active_page(0);
        header_click(pointer,lv_tabview_get_tab_button(tabview,1)); check_active_page(1);
        lv_obj_t * node_back=lv_obj_get_child(lv_obj_get_parent(node_detail_title),0);
        header_click(pointer,node_back); assert(!selected_node && deleted_widgets==1); check_active_page(1);
        /* The same contact can move down the list when a different peer sends. */
        header_click(pointer,lv_tabview_get_tab_button(tabview,0)); show_chat_section(CHAT_HOME); render();
        header_click(pointer,lv_obj_get_child(chat_category_buttons[1],1));
        received(0xaf903b6e,mock.self,0,"Trail update"); render();
        card=lv_obj_get_child(conversation_list,0); assert(contains_text(card,"Trail team"));
        watch_first_child(conversation_list); press_control(pointer,s%2 ? lv_obj_get_child(card,1) : card);
        received(0x87654321,mock.self,0,"New hill message"); refresh(NULL); render();
        release_control(pointer); render();
        assert(active_chat>=0 && chats[active_chat].peer==0xaf903b6e && deleted_widgets==0); check_active_page(0);
        edit_text(input,"Reply to trail"); render(); unsigned sent_before=sends;
        press_control(pointer,send_button); received(0xaf903b6e,mock.self,0,"Incoming during send"); refresh(NULL); render();
        release_control(pointer); render();
        assert(sends==sent_before+1 && sent_to==0xaf903b6e && !*lv_textarea_get_text(input)); check_active_page(0);
        lv_obj_t * thread_back=lv_obj_get_child(lv_obj_get_child(chat_thread,0),0);
        header_click(pointer,thread_back); assert(active_chat==-1 && deleted_widgets==1);
        assert(contains_text(conversation_list,"New hill message"));
        lv_obj_t * list_back=lv_obj_get_child(lv_obj_get_child(chat_list_page,0),0);
        header_click(pointer,list_back); assert(chat_section==CHAT_HOME);
        header_click(pointer,lv_obj_get_child(chat_category_buttons[0],1));
        assert(chat_section==CHAT_CHANNELS && lv_obj_get_child_count(conversation_list)==1);
        watch_first_child(conversation_list); press_control(pointer,lv_obj_get_child(conversation_list,0));
        received(0xaf903b6e,MESH_BROADCAST_NODE,3,"Channel update"); refresh(NULL); render();
        release_control(pointer); render();
        assert(active_chat>=0 && chats[active_chat].peer==MESH_BROADCAST_NODE && chats[active_chat].channel==3 && deleted_widgets==0);
        check_active_page(0); header_click(pointer,thread_back); header_click(pointer,list_back);
        /* A map redraw and node reorder must not change the marker's identity. */
        header_click(pointer,lv_tabview_get_tab_button(tabview,2));
        map_center_lat=map_center_lon=0; map_center_valid=true; map_zoom=2; map_recenter_requested=true; render_map(); render();
        lv_obj_t * canvas=lv_obj_get_child(map_surface,0), * marker=NULL;
        for(uint32_t i=0;i<lv_obj_get_child_count(canvas);++i) {
            lv_obj_t * child=lv_obj_get_child(canvas,(int32_t)i);
            if(lv_obj_check_type(child,&lv_button_class)) { marker=child; break; }
        }
        assert(marker); watch_first_child(map_surface); press_control(pointer,marker);
        mesh_node_t swap=mock.nodes[0]; mock.nodes[0]=mock.nodes[2]; mock.nodes[2]=swap;
        ++mock.revision; refresh(NULL); render(); release_control(pointer);
        assert(contains_text(map_status,"!12345678") && deleted_widgets==0); check_active_page(2);
        render(); assert(deleted_widgets==1 && !map_dirty && contains_text(map_status,"!12345678"));
        swap=mock.nodes[0]; mock.nodes[0]=mock.nodes[2]; mock.nodes[2]=swap; ++mock.revision; render();
        unsigned before_zoom=map_zoom; header_click(pointer,map_zoom_in); assert(map_zoom==before_zoom+1); check_active_page(2);
        header_click(pointer,map_zoom_out); assert(map_zoom==before_zoom); check_active_page(2);
        header_click(pointer,map_fit); check_active_page(2);
        /* Every settings category and its return control uses pointer hit testing. */
        header_click(pointer,lv_tabview_get_tab_button(tabview,3)); show_settings(-1); render();
        for(int section=0;section<SETTINGS_COUNT;++section) {
            lv_obj_scroll_to_view_recursive(settings_entries[section],LV_ANIM_OFF); render();
            lv_obj_t * entry=settings_entries[section];
            header_click(pointer,s%2 ? lv_obj_get_child(entry,1) : lv_obj_get_child(entry,0));
            assert(settings_section==section); check_active_page(3);
            for(int i=0;i<SETTINGS_COUNT;++i) assert(lv_obj_is_hidden(settings_sections[i])==(i!=section));
            if(section==SETTINGS_DEVICE) {
                lv_obj_scroll_to_view_recursive(node_name,LV_ANIM_OFF); render();
                header_click(pointer,node_name); assert(!lv_obj_is_hidden(keyboard));
            }
            header_click(pointer,settings_back);
            assert(settings_section==-1 && lv_obj_is_hidden(keyboard)); check_active_page(3);
        }
        for(unsigned action=0;action<2;++action) {
            header_click(pointer,header_activity); assert(!lv_obj_is_hidden(activity_popup));
            lv_obj_t * entry=lv_obj_get_child(lv_obj_get_child(activity_popup,-1),(int32_t)action);
            lv_obj_scroll_to_view_recursive(entry,LV_ANIM_OFF); render(); header_click(pointer,entry);
            assert(lv_obj_is_hidden(activity_popup) && settings_section==(action ? SETTINGS_CONNECTION : SETTINGS_DEVICE));
            check_active_page(3); header_click(pointer,settings_back);
        }
        show_settings(SETTINGS_CONNECTION); render();
        lv_obj_scroll_to_view_recursive(stop_button,LV_ANIM_OFF); render(); unsigned before_stop=stops;
        header_click(pointer,stop_button); assert(stops==before_stop+1 && !mock.active); check_active_page(3);
        unsigned before_connect=connects; header_click(pointer,connect_button); assert(connects==before_connect+1); check_active_page(3);
        mock.active=mock.config_ready=true; ++mock.revision; render();
        show_settings(SETTINGS_CHANNEL); edit_text(channel,"Team"); render();
        unsigned before_apply=applies; header_click(pointer,start_button);
        assert(applies==before_apply+1 && !strcmp(applied_config.channel,"Team")); check_active_page(3);
        /* A second tap while awaiting readback must not send another Apply. */
        header_click(pointer,start_button); assert(applies==before_apply+1);
        mock_config=applied_config; mock.config_status=MESH_CONFIG_VERIFIED; ++mock.config_revision; ++mock.revision; render();
        header_click(pointer,settings_back); check_active_page(3);
    }
    /* A disabled channel's cache slot can be reused while its old row is held. */
    mock.message_count=0; ++mock.revision; refresh(NULL);
    show_chat_section(CHAT_CHANNELS); render();
    for(uint32_t peer=1;chat_count<MESH_CHATS_MAX;++peer) assert(ensure_chat(peer,0)>=0);
    press_control(pointer,lv_obj_get_child(conversation_list,0));
    mock.config_ready=false; mock.channels[3].enabled=false;
    mock.node_count=4; mock.nodes[3]=(mesh_node_t){.id=0x55667788,.name="New peer"};
    ++mock.revision; refresh(NULL); render(); release_control(pointer); render();
    assert(active_chat>=0 && chats[active_chat].peer==MESH_BROADCAST_NODE && chats[active_chat].channel==3);
    check_active_page(0);
    app_ui_destroy(); lv_indev_delete(pointer);
}
static void navigation_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.active=mock.config_ready=true;
    mock.revision=mock.config_revision=1; mock.channels[0].enabled=true;
    strcpy(mock.channels[0].name,"LongFast");
    mock.node_count=2;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="Local",.short_name="ME"};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Trail team",.short_name="3b6e"};
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,dropdown_touch_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    app_ui_create((mesh_backend_t *)&mock); render();
    const int sizes[][2]={{568,1232},{1232,568},{320,480},{480,320}};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        show_chat_section(CHAT_DIRECT); render();
        header_click(pointer,contact_search); assert(!lv_obj_is_hidden(keyboard));
        /* A category transition must not refocus a control on another tab. */
        show_chat_section(CHAT_HOME); render();
        check_active_page(0);
        for(unsigned round=0;round<12;++round) {
            header_click(pointer,lv_tabview_get_tab_button(tabview,0)); show_chat_section(CHAT_HOME); render();
            navigation_tap(pointer,lv_tabview_get_tab_button(tabview,1),0,0);
            navigation_tap(pointer,lv_tabview_get_tab_button(tabview,0),0,0);
            lv_obj_t * target=round%3==0 ? chat_category_buttons[0] : lv_obj_get_child(chat_category_buttons[0],round%3-1);
            navigation_tap(pointer,target,(int)(round%3)*4-4,(int)(round%3)*4-4);
            ++mock.rx; ++mock.revision;
            for(unsigned n=0;n<6;++n) render();
            check_active_page(0); assert(chat_section==CHAT_CHANNELS);
            assert(!lv_obj_is_hidden(chat_list_page) && lv_obj_is_hidden(chat_home));
            assert(contains_text(conversation_list,"LongFast"));
        }
        show_chat_section(CHAT_HOME); render();
        navigation_tap(pointer,chat_category_buttons[0],0,-20);
        for(unsigned n=0;n<8;++n) render();
        check_active_page(0);
        /* A list fling at its bottom must stay on its owning page. */
        header_click(pointer,lv_tabview_get_tab_button(tabview,1)); render();
        /* A stale focus change must not scroll the viewport to an offscreen
         * control. Only a navigation action may change the visible page. */
        lv_group_focus_obj(map_zoom_in);
        for(unsigned n=0;n<6;++n) render();
        check_active_page(1);
        for(unsigned click=0;click<12;++click) {
            unsigned before=announces;
            lv_area_t area; lv_obj_get_coords(click%2 ? lv_obj_get_child(announce_button,0) : announce_button,&area);
            header_pointer_data=(lv_indev_data_t){.point={(area.x1+area.x2)/2,(area.y1+area.y2)/2},.state=LV_INDEV_STATE_PRESSED};
            lv_tick_inc(20); lv_indev_read(pointer);
            /* The finger stays still while focus animations and timers run. */
            for(unsigned n=0;n<4;++n) { lv_tick_inc(20); lv_timer_handler(); lv_indev_read(pointer); }
            header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(20); lv_indev_read(pointer); render();
            assert(announces==before+1); check_active_page(1);
            /* Same snapshots as the daemon's refresh/readback sequence. */
            mock.config_ready=false; memset(mock.channels,0,sizeof(mock.channels)); ++mock.revision; render(); check_active_page(1);
            ++mock.nodes[1].last_heard; ++mock.revision; render(); check_active_page(1);
            mock.config_ready=true; mock.channels[0].enabled=true; strcpy(mock.channels[0].name,"LongFast");
            ++mock.config_revision; ++mock.revision; render(); check_active_page(1);
        }
        lv_obj_scroll_to_y(node_list,LV_COORD_MAX,LV_ANIM_OFF);
        navigation_tap(pointer,node_list,0,-40);
        for(unsigned n=0;n<8;++n) render();
        check_active_page(1);
        header_click(pointer,node_search); assert(!lv_obj_is_hidden(keyboard));
        navigation_tap(pointer,lv_tabview_get_tab_button(tabview,0),0,0);
        render(); check_active_page(0); assert(lv_obj_is_hidden(keyboard));
        show_chat_section(CHAT_HOME); render();
        navigation_tap(pointer,chat_category_buttons[0],0,0); render(); check_active_page(0);
        assert(chat_section==CHAT_CHANNELS);
        for(unsigned tab=1;tab<4;++tab) {
            header_click(pointer,lv_tabview_get_tab_button(tabview,(int32_t)tab));
            check_active_page(tab);
        }
        /* Category entry explicitly chooses Chat even from another tab. */
        show_chat_section(CHAT_CHANNELS); render(); check_active_page(0);
        assert(contains_text(conversation_list,"LongFast"));
        if(s==0) {
            /* Page navigation is explicit; gestures still belong to the page. */
            show_chat_section(CHAT_HOME); render();
            lv_area_t area; lv_obj_get_coords(chat_home,&area);
            int x=area.x2-20, y=(area.y1+area.y2)/2;
            header_pointer_data=(lv_indev_data_t){.point={x,y},.state=LV_INDEV_STATE_PRESSED};
            lv_tick_inc(20); lv_indev_read(pointer);
            for(int step=1;step<=4;++step) {
                header_pointer_data.point.x=x-(area.x2-area.x1-40)*step/4;
                lv_tick_inc(30); lv_indev_read(pointer);
            }
            header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(20); lv_indev_read(pointer);
            for(unsigned n=0;n<8;++n) render();
            check_active_page(0);
            header_click(pointer,lv_tabview_get_tab_button(tabview,0)); render(); check_active_page(0);
        }
    }
    app_ui_destroy(); lv_indev_delete(pointer);
}
static void settings_dropdown_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.active=mock.config_ready=true;
    mock.revision=mock.config_revision=1;
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,dropdown_touch_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    lv_indev_set_scroll_limit(pointer,5); /* The shared Wayland backend's touch threshold. */
    app_ui_create((mesh_backend_t *)&mock); render();
    const int sizes[][2]={{568,1232},{1232,568},{320,480},{480,320}};
    lv_obj_t * fields[]={region,modem_preset,hops,tx_enabled,role,power};
    const int sections[]={SETTINGS_LORA,SETTINGS_LORA,SETTINGS_LORA,SETTINGS_LORA,SETTINGS_DEVICE,SETTINGS_ADVANCED};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        for(unsigned i=0;i<6;++i) {
            show_settings(sections[i]); render();
            lv_obj_scroll_to_view_recursive(fields[i],LV_ANIM_OFF); render();
            header_click(pointer,fields[i]);
            assert(lv_dropdown_is_open(fields[i]));
            lv_obj_t * list=lv_dropdown_get_list(fields[i]);
            lv_obj_t * text=lv_obj_get_child(list,0);
            lv_obj_scroll_to_y(list,0,LV_ANIM_OFF); render();
            lv_area_t area; lv_obj_get_coords(text,&area);
            int line=lv_font_get_line_height(lv_obj_get_style_text_font(text,LV_PART_MAIN));
            int pitch=line+lv_obj_get_style_text_line_space(text,LV_PART_MAIN);
            unsigned choice=lv_dropdown_get_selected(fields[i])==0 ? 1 : 0;
            int x=area.x1+8, y=area.y1+(int)choice*pitch+line/2;
            if(s==0 && i==0) capture("settings-dropdown-portrait.ppm",display);
            header_pointer_data=(lv_indev_data_t){.point={x,y},.state=LV_INDEV_STATE_PRESSED};
            lv_tick_inc(30); lv_indev_read(pointer);
            assert(lv_obj_has_state(list,LV_STATE_PRESSED));
            header_pointer_data.point.x+=6; header_pointer_data.point.y+=8;
            lv_tick_inc(30); lv_indev_read(pointer);
            ++mock.revision; render(); /* Background status updates during the tap. */
            header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(30); lv_indev_read(pointer); render();
            assert(!lv_dropdown_is_open(fields[i]));
            assert(lv_dropdown_get_selected(fields[i])==choice);
            assert(radio_dirty && contains_text(radio_save_status,"Unsaved changes"));
        }
    }
    lv_display_set_resolution(display,568,1232); render();
    for(unsigned i=0;i<6;++i) {
        show_settings(sections[i]); render();
        lv_obj_scroll_to_view_recursive(fields[i],LV_ANIM_OFF); render();
        header_click(pointer,fields[i]); assert(lv_dropdown_is_open(fields[i]));
        lv_obj_t * list=lv_dropdown_get_list(fields[i]), * text=lv_obj_get_child(list,0);
        unsigned before=lv_dropdown_get_selected(fields[i]);
        lv_obj_scroll_to_y(list,0,LV_ANIM_OFF); render();
        if(lv_obj_get_scroll_bottom(list)>80) {
            lv_area_t area; lv_obj_get_coords(list,&area);
            int x=(area.x1+area.x2)/2, y=area.y2-30;
            header_pointer_data=(lv_indev_data_t){.point={x,y},.state=LV_INDEV_STATE_PRESSED};
            lv_tick_inc(30); lv_indev_read(pointer);
            for(int step=1;step<=4;++step) {
                header_pointer_data.point.y=y-step*20; lv_tick_inc(30); lv_indev_read(pointer);
            }
            header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(30); lv_indev_read(pointer);
            for(unsigned n=0;n<8;++n) render();
            assert(lv_dropdown_is_open(fields[i]) && lv_dropdown_get_selected(fields[i])==before);
            assert(lv_obj_get_scroll_y(list)>0); /* Drag scrolls, never picks a row. */
        }
        lv_obj_scroll_to_y(list,LV_COORD_MAX,LV_ANIM_OFF); render();
        lv_area_t text_area,list_area; lv_obj_get_coords(text,&text_area); lv_obj_get_coords(list,&list_area);
        int line=lv_font_get_line_height(lv_obj_get_style_text_font(text,LV_PART_MAIN));
        int pitch=line+lv_obj_get_style_text_line_space(text,LV_PART_MAIN);
        unsigned choice=lv_dropdown_get_option_count(fields[i])-1;
        header_click_at(pointer,(list_area.x1+list_area.x2)/2,text_area.y1+(int)choice*pitch+line/2);
        assert(!lv_dropdown_is_open(fields[i]) && lv_dropdown_get_selected(fields[i])==choice);
        /* Tapping outside dismisses without changing the selected value. */
        header_click(pointer,fields[i]); assert(lv_dropdown_is_open(fields[i]));
        header_click_at(pointer,2,66);
        assert(!lv_dropdown_is_open(fields[i]) && lv_dropdown_get_selected(fields[i])==choice);
    }
    unsigned before_apply=applies;
    header_click(pointer,start_button);
    assert(applies==before_apply+1);
    assert(applied_config.region==region_value(lv_dropdown_get_selected(region)));
    assert(applied_config.modem_preset==lv_dropdown_get_selected(modem_preset));
    assert(applied_config.role==role_value(lv_dropdown_get_selected(role)));
    assert(applied_config.power==(int)lv_dropdown_get_selected(power));
    assert(applied_config.hops==lv_dropdown_get_selected(hops));
    assert(applied_config.tx_enabled==(lv_dropdown_get_selected(tx_enabled)==0));
    app_ui_destroy(); lv_indev_delete(pointer);
}
static void header_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.active=mock.config_ready=true;
    mock.revision=mock.config_revision=1; mock.tx=14; mock.rx=362; mock.node_count=3;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="LILYGO CM0",.short_name="CM01",.battery=101};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Trail team",.short_name="3b6e",.battery=85};
    mock.nodes[2]=(mesh_node_t){.id=0x87654321,.name="Hill station",.short_name="4321",.battery=70};
    strcpy(mock_config.name,"LILYGO CM0"); strcpy(mock_config.short_name,"CM01");
    strcpy(mock_config.channel,"LongFast"); strcpy(mock_config.key,"AQ==");
    strcpy(mock.connection_detail,"TCP connected in 12 ms; settings synced in 28 ms");
    strcpy(mock.message,"Device settings loaded");
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,header_pointer_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render();
    const int sizes[][2]={{568,1168},{1232,568},{320,480},{480,320}};
    const char * names[]={"portrait","landscape","small-portrait","small-landscape"};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        assert(lv_obj_is_hidden(activity_popup));
        check_inside(header_device,app_header); check_inside(header_activity,app_header); check_inside(device_avatar,header_device);
        assert(lv_obj_get_height(header_status)<22); // State must fit a single line even on 320 px screens.
        char filename[90]; snprintf(filename,sizeof(filename),"header-%s.ppm",names[s]); capture(filename,display);
        header_click(pointer,header_activity); assert(!lv_obj_is_hidden(activity_popup));
        check_inside(activity_popup,screen); check_inside(activity_close,activity_popup);
        assert(contains_text(activity_tx,"14") && contains_text(activity_rx,"362") && contains_text(identity,"!12345678"));
        snprintf(filename,sizeof(filename),"header-activity-%s.ppm",names[s]); capture(filename,display);
        header_click(pointer,activity_close); assert(lv_obj_is_hidden(activity_popup));
        header_click(pointer,header_device); assert(!lv_obj_is_hidden(activity_popup));
        header_click_at(pointer,2,66); assert(lv_obj_is_hidden(activity_popup)); // Outside press dismisses.
        header_click(pointer,header_activity); assert(!lv_obj_is_hidden(activity_popup));
        header_click(pointer,lv_tabview_get_tab_button(tabview,0));
        assert(lv_obj_is_hidden(activity_popup) && lv_tabview_get_tab_active(tabview)==0); // Same tap navigates.
        header_click(pointer,header_activity); assert(!lv_obj_is_hidden(activity_popup));
        lv_tabview_set_active(tabview,1,LV_ANIM_OFF); lv_obj_send_event(tabview,LV_EVENT_VALUE_CHANGED,NULL);
        render(); assert(lv_obj_is_hidden(activity_popup)); // Swipe-driven tab changes report VALUE_CHANGED.
        header_click(pointer,header_activity); // Next resize must dismiss.
    }
    close_activity(); mock.active=mock.config_ready=false; ++mock.revision; render();
    assert(contains_text(header_status,"Offline") && !lv_obj_is_hidden(header_link_symbol) && lv_obj_is_hidden(header_link_lines[0]));
    lv_display_set_resolution(display,568,1168); render(); capture("header-offline-portrait.ppm",display);
    mock.busy=true; ++mock.revision; render(); assert(contains_text(header_status,"Linking"));
    mock.busy=false; mock.active=true; ++mock.revision; render(); assert(contains_text(header_status,"Syncing"));
    capture("header-syncing-portrait.ppm",display);
    mock.config_ready=true; ++mock.tx; ++mock.revision; render();
    header_click(pointer,header_activity); assert(contains_text(activity_tx,"15") && contains_text(header_status,"Online"));
    mock.rx=363; ++mock.revision; render(); assert(contains_text(activity_rx,"363")); // Live popover updates.
    header_click(pointer,lv_obj_get_child(lv_obj_get_child(activity_popup,-1),1));
    assert(settings_section==SETTINGS_CONNECTION && lv_obj_is_hidden(activity_popup));
    show_settings(SETTINGS_DEVICE); render(); header_click(pointer,node_name);
    assert(!lv_obj_is_hidden(keyboard));
    header_click(pointer,header_device);
    assert(lv_obj_is_hidden(keyboard) && !lv_obj_is_hidden(activity_popup) && lv_tabview_get_tab_active(tabview)==3);
    header_click(pointer,activity_close); header_click(pointer,node_name);
    assert(!lv_obj_is_hidden(keyboard) && lv_obj_is_hidden(activity_popup)); hide_keyboard();
    mock.self=0; mock_config.name[0]=mock_config.short_name[0]=0; ++mock.revision; render();
    assert(contains_text(device_avatar,"ME") && !contains_text(identity,"!00000000"));
    app_ui_destroy();
    /* LVGL keeps its own input callbacks; only the application's observer is removed. */
    for(uint32_t i=0;i<lv_indev_get_event_count(pointer);++i)
        assert(lv_event_dsc_get_cb(lv_indev_get_event_dsc(pointer,i))!=activity_pointer_event);
    lv_indev_delete(pointer);
}
static void map_layout_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); memset(&mock_download,0,sizeof(mock_download));
    mock.self=0x12345678; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    strcpy(mock_config.name,"LILYGO CM0"); strcpy(mock_config.short_name,"CM01");
    has_saved_view=true; saved_view=(mesh_map_view_t){25,105,2,3};
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,header_pointer_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock);
    lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
    const int sizes[][2]={{568,1168},{1232,568},{320,480},{480,320}};
    const char * names[]={"portrait","landscape","small-portrait","small-landscape"};
    for(unsigned s=0;s<4;++s) {
        double before_lat=map_center_lat, before_lon=map_center_lon;
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        assert(lv_obj_is_hidden(map_download_panel) && lv_tabview_get_tab_active(tabview)==2);
        assert(fabs(map_center_lat-before_lat)<0.4 && fabs(map_center_lon-before_lon)<0.4);
        check_inside(map_surface,pages[2]); check_inside(map_download_toggle,map_view);
        check_inside(map_fit,map_view); check_inside(map_zoom_controls,map_view); check_inside(map_attribution,map_view);
        assert(lv_obj_get_height(map_surface)*100/lv_obj_get_height(pages[2])>=75);
        int32_t height=lv_obj_get_height(map_surface); unsigned before_zoom=map_zoom;
        char filename[90]; snprintf(filename,sizeof(filename),"map-layout-%s.ppm",names[s]); capture(filename,display);
        header_click(pointer,map_download_toggle); assert(!lv_obj_is_hidden(map_download_panel));
        check_inside(map_download_panel,map_view); check_inside(map_download_close,map_download_panel);
        assert(lv_obj_get_height(map_surface)==height && map_zoom==before_zoom && !mock_download.active);
        snprintf(filename,sizeof(filename),"map-panel-%s.ppm",names[s]); capture(filename,display);
        header_click(pointer,map_download_close); assert(lv_obj_is_hidden(map_download_panel));
        header_click(pointer,map_download_toggle);
        header_click(pointer,lv_tabview_get_tab_button(tabview,0));
        assert(lv_obj_is_hidden(map_download_panel) && lv_tabview_get_tab_active(tabview)==0);
        header_click(pointer,lv_tabview_get_tab_button(tabview,2)); render();
        header_click(pointer,map_download_toggle); // Rotation dismisses without losing the map.
    }
    lv_display_set_resolution(display,568,1168); render();
    header_click(pointer,map_download_toggle); assert(!lv_obj_is_hidden(map_download_panel));
    header_click(pointer,map_download_scope); assert(lv_dropdown_is_open(map_download_scope));
    header_click(pointer,lv_dropdown_get_list(map_download_scope));
    assert(!lv_obj_is_hidden(map_download_panel) && !lv_dropdown_is_open(map_download_scope));
    lv_dropdown_set_selected(map_download_scope,3);
    header_click(pointer,map_download); assert(mock_download.active);
    mock_download.total=1360; mock_download.cached=16; mock_download.downloaded=120; mock_download.completed=136;
    mock_download.bytes=5242880; mock_download.bytes_per_second=40960; mock_download.remaining_seconds=60; render();
    assert(contains_text(map_download_toggle,"10%") && contains_text(map_download,"Stop download"));
    capture("map-panel-progress-portrait.ppm",display);
    header_click(pointer,map_download_close); assert(mock_download.active && lv_obj_is_hidden(map_download_panel));
    capture("map-layout-progress-portrait.ppm",display);
    header_click(pointer,map_download_toggle); unsigned cancels=download_cancels;
    header_click(pointer,map_download); assert(download_cancels==cancels+1 && mock_download.cancelling);
    assert(lv_obj_has_state(map_download,LV_STATE_DISABLED));
    mock_download.active=mock_download.cancelling=false; strcpy(mock_download.message,"Stopped. Saved tiles are kept."); render();
    assert(!lv_obj_has_state(map_download,LV_STATE_DISABLED) && mock_download.cached==16);
    header_click(pointer,map_download); assert(mock_download.active && !mock_download.cancelling && mock_download.cached==16);
    mock_download.active=false; mock_download.error=true; strcpy(mock_download.message,"Network unavailable"); render();
    assert(contains_text(map_download_status,"Network unavailable"));
    header_click(pointer,map_download_close); mock_download.error=false; render();
    /* Dismissing the panel by dragging the map must also keep the tools fixed. */
    header_click(pointer,map_download_toggle);
    lv_area_t tool_before, tool_after, map_area; lv_obj_get_coords(map_download_toggle,&tool_before);
    lv_obj_get_coords(map_surface,&map_area);
    int drag_x=(map_area.x1+map_area.x2)/2, drag_y=map_area.y2-90;
    header_pointer_data.point=(lv_point_t){drag_x,drag_y}; header_pointer_data.state=LV_INDEV_STATE_PRESSED;
    lv_tick_inc(30); lv_indev_read(pointer);
    header_pointer_data.point.x-=80; lv_tick_inc(30); lv_indev_read(pointer);
    header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(30); lv_indev_read(pointer); render();
    lv_obj_get_coords(map_download_toggle,&tool_after);
    assert(lv_obj_is_hidden(map_download_panel) && !memcmp(&tool_before,&tool_after,sizeof(tool_before)));
    /* Fit must include both nodes, including when they straddle the date line. */
    mock.node_count=3;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.position=true,.latitude=100000000,.longitude=1790000000};
    mock.nodes[1]=(mesh_node_t){.id=42,.position=true,.latitude=110000000,.longitude=-1790000000};
    mock.nodes[2]=(mesh_node_t){.id=43,.position=false}; ++mock.revision; render();
    header_click(pointer,map_fit);
    assert(fabs(map_center_lon)>179 && map_zoom>2 && map_center_lat>10 && map_center_lat<11);
    lv_obj_t * canvas=lv_obj_get_child(map_surface,0);
    check_inside(lv_obj_get_child(canvas,-1),map_surface); check_inside(lv_obj_get_child(canvas,-2),map_surface);
    mock.nodes[0].latitude=220000000; mock.nodes[0].longitude=1130000000;
    mock.nodes[1].latitude=240000000; mock.nodes[1].longitude=1150000000; ++mock.revision; render();
    header_click(pointer,map_fit); assert(fabs(map_center_lon-114)<0.001 && map_center_lat>22 && map_center_lat<24);
    canvas=lv_obj_get_child(map_surface,0);
    check_inside(lv_obj_get_child(canvas,-1),map_surface); check_inside(lv_obj_get_child(canvas,-2),map_surface);
    mock.node_count=0; ++mock.revision; render();
    double lat=map_center_lat, lon=map_center_lon; unsigned zoom=map_zoom;
    header_click(pointer,map_fit); assert(map_center_lat==lat && map_center_lon==lon && map_zoom==zoom);
    assert(contains_text(map_status,"No nodes with a position"));
    app_ui_destroy(); lv_indev_delete(pointer);
}
static void check_map_coverage(void) {
    lv_obj_t * canvas=lv_obj_get_child(map_surface,0);
    int width=lv_obj_get_content_width(map_surface), height=lv_obj_get_content_height(map_surface);
    int sx=lv_obj_get_scroll_x(map_surface), sy=lv_obj_get_scroll_y(map_surface);
    int world=1<<map_zoom;
    assert(map_columns<=MAP_GRID_MAX && map_rows<=MAP_GRID_MAX);
    assert(sx>=0 && sx+width<=lv_obj_get_width(canvas));
    assert(sy>=0 && sy+height<=lv_obj_get_height(canvas));
    assert(map_base_y>=0 && map_base_y*map_tile_pitch+sy+height<=world*map_tile_pitch);
    assert(map_tile_count==(size_t)(map_rows*map_columns));
    assert(map_cached_mask()==map_tiles_mask);
    for(uint32_t i=0;i<lv_obj_get_child_count(canvas);++i)
        assert(lv_obj_check_type(lv_obj_get_child(canvas,(int32_t)i),&lv_image_class));
}
static void map_boundary_drag(lv_indev_t * pointer, int dx, int dy) {
    lv_area_t area; lv_obj_get_coords(map_surface,&area);
    int x=(area.x1+area.x2)/2, y=(area.y1+area.y2)/2;
    header_pointer_data=(lv_indev_data_t){.point={x,y},.state=LV_INDEV_STATE_PRESSED};
    lv_tick_inc(25); lv_indev_read(pointer);
    for(int i=1;i<=3;++i) {
        header_pointer_data.point=(lv_point_t){x+dx*i/3,y+dy*i/3};
        lv_tick_inc(25); lv_indev_read(pointer); check_map_coverage();
    }
    header_pointer_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(25); lv_indev_read(pointer);
    for(unsigned i=0;i<30;++i) { lv_tick_inc(40); lv_timer_handler(); check_map_coverage(); }
    assert(lv_tabview_get_tab_active(tabview)==2);
}
static void map_boundary_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); memset(&mock_download,0,sizeof(mock_download));
    mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    /* Reproduce the saved view in the photo: Antarctica above a blank grid. */
    has_saved_view=true; saved_view=(mesh_map_view_t){-80,130,2,3};
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,header_pointer_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    lv_display_set_resolution(display,568,1232); app_ui_create((mesh_backend_t *)&mock);
    lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render(); capture("map-south-boundary.ppm",display);
    check_map_coverage();
    /* Both poles, rotation, and Z2 viewports taller than the 1024px source. */
    const int sizes[][2]={{568,1232},{1232,568},{320,480},{480,320},{1232,1232}};
    for(unsigned s=0;s<5;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        for(unsigned zoom=2;zoom<=3;++zoom) for(int pole=-1;pole<=1;pole+=2) {
            map_center_lat=85.0*pole; map_center_lon=130; map_center_valid=true;
            map_set_zoom(zoom); render(); check_map_coverage();
            map_boundary_drag(pointer,0,pole*110);
            /* Programmatic/focus scroll and very large fling steps are bounded too. */
            lv_obj_scroll_by(map_surface,0,pole*2000,LV_ANIM_OFF); check_map_coverage(); render(); check_map_coverage();
            unsigned prior_zoom=map_zoom;
            lv_obj_send_event(map_zoom_in,LV_EVENT_CLICKED,NULL); render(); check_map_coverage();
            lv_obj_send_event(map_zoom_out,LV_EVENT_CLICKED,NULL); render(); check_map_coverage();
            assert(map_zoom==prior_zoom);
        }
    }
    /* Longitude still wraps continuously across +/-180 degrees. */
    lv_display_set_resolution(display,568,1232); render();
    map_center_lat=0; map_center_lon=179; map_set_zoom(3); render();
    lv_obj_scroll_to_x(map_surface,lv_obj_get_scroll_x(map_surface)+128,LV_ANIM_OFF); render(); check_map_coverage();
    assert(map_center_lon< -150 && map_center_lon>=-180);
    map_boundary_drag(pointer,-140,0); check_map_coverage();
    map_center_lon=130; map_center_lat=-85; map_set_zoom(2); render();
    capture("map-boundary-portrait.ppm",display);
    double lat=map_center_lat, lon=map_center_lon;
    app_ui_destroy(); app_ui_create((mesh_backend_t *)&mock); lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
    check_map_coverage(); assert(fabs(map_center_lat-lat)<0.01 && fabs(map_center_lon-lon)<0.01);
    lv_display_set_resolution(display,1232,568); render(); check_map_coverage();
    capture("map-boundary-landscape.ppm",display);
    app_ui_destroy(); lv_indev_delete(pointer);
}
static lv_indev_data_t physical_key_data;
static void physical_key_read(lv_indev_t * indev, lv_indev_data_t * data) { (void)indev; *data=physical_key_data; }
static void physical_key(lv_indev_t * indev, uint32_t code) {
    physical_key_data.key=code; physical_key_data.state=LV_INDEV_STATE_PRESSED;
    lv_tick_inc(10); lv_indev_read(indev);
    physical_key_data.state=LV_INDEV_STATE_RELEASED; lv_tick_inc(10); lv_indev_read(indev);
}
static void keyboard_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.active=mock.config_ready=true;
    mock.revision=mock.config_revision=1; mock.primary_channel=3;
    mock.channels[3].enabled=true; strcpy(mock.channels[3].name,"LongFast");
    mock.node_count=2;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="My device",.short_name="ME",.battery=101};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Trail team",.short_name="3b6e",.battery=85};
    lv_indev_t * keys=lv_indev_create(); lv_indev_set_type(keys,LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_display(keys,display); lv_indev_set_read_cb(keys,physical_key_read); lv_indev_set_mode(keys,LV_INDEV_MODE_EVENT);
    lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,header_pointer_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    keyboard_sync_focus(); lv_group_focus_obj(chat_category_buttons[1]);
    physical_key(keys,LV_KEY_ENTER); render(); assert(chat_section==CHAT_DIRECT);
    keyboard_sync_focus(); lv_group_focus_obj(lv_obj_get_child(conversation_list,0));
    physical_key(keys,LV_KEY_ENTER); render(); assert(active_chat>=0 && chats[active_chat].peer==0xaf903b6e);
    keyboard_sync_focus(); lv_group_focus_obj(input);
    physical_key(keys,'H'); physical_key(keys,'i'); physical_key(keys,LV_KEY_ENTER); physical_key(keys,'!');
    assert(!strcmp(lv_textarea_get_text(input),"Hi\n!") && lv_obj_is_hidden(keyboard));
    physical_key(keys,LV_KEY_BACKSPACE); assert(!strcmp(lv_textarea_get_text(input),"Hi\n"));
    physical_key(keys,LV_KEY_HOME); physical_key(keys,LV_KEY_DEL);
    assert(!strcmp(lv_textarea_get_text(input),"i\n"));
    /* Sending is explicit: Enter in a multiline editor inserts a newline;
     * Tab to Send and Enter activates the button, preserving DM destination. */
    unsigned before=sends;
    physical_key(keys,LV_KEY_NEXT); assert(lv_group_get_focused(group)==send_button);
    physical_key(keys,LV_KEY_PREV); assert(lv_group_get_focused(group)==input);
    physical_key(keys,LV_KEY_NEXT); physical_key(keys,LV_KEY_ENTER); render();
    assert(sends==before+1 && sent_to==0xaf903b6e && !*lv_textarea_get_text(input) && lv_obj_is_hidden(keyboard));
    /* Touch and physical input can alternate without moving the tabs. */
    header_click(pointer,input); assert(!lv_obj_is_hidden(keyboard));
    physical_key(keys,'A'); render(); assert(!strcmp(lv_textarea_get_text(input),"A") && lv_obj_is_hidden(keyboard)); check_controls();
    header_click(pointer,input); physical_key(keys,LV_KEY_ESC); render(); assert(lv_obj_is_hidden(keyboard));
    header_click(pointer,header_activity); assert(!lv_obj_is_hidden(activity_popup));
    physical_key(keys,LV_KEY_ESC); render(); assert(lv_obj_is_hidden(activity_popup));
    const int sizes[][2]={{568,1168},{1232,568},{320,480},{480,320}};
    for(unsigned s=0;s<4;++s) {
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]); render();
        for(unsigned tab=0;tab<4;++tab) {
            lv_obj_send_event(lv_tabview_get_tab_button(tabview,tab),LV_EVENT_CLICKED,NULL); render();
            keyboard_sync_focus(); lv_group_focus_obj(lv_tabview_get_tab_button(tabview,tab));
            unsigned count=lv_group_get_obj_count(group);
            for(unsigned i=0;i<count+2;++i) {
                physical_key(keys,LV_KEY_NEXT); render();
                lv_obj_t * focused=lv_group_get_focused(group); assert(focused && !lv_obj_is_hidden(focused));
                for(unsigned other=0;other<4;++other) if(other!=tab) assert(!object_within(focused,pages[other]));
                assert(lv_tabview_get_tab_active(tabview)==tab); check_navigation();
            }
        }
    }
    lv_display_set_resolution(display,568,1168); render();
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,1),LV_EVENT_CLICKED,NULL); render();
    keyboard_sync_focus(); lv_group_focus_obj(lv_obj_get_child(node_list,1));
    physical_key(keys,LV_KEY_ENTER); render(); assert(selected_node==0xaf903b6e);
    show_settings(SETTINGS_DEVICE); render(); keyboard_sync_focus(); lv_group_focus_obj(short_name);
    lv_textarea_set_text(short_name,""); physical_key(keys,'A'); physical_key(keys,'1');
    physical_key(keys,LV_KEY_ENTER); render();
    assert(!strcmp(lv_textarea_get_text(short_name),"A1") && radio_dirty && lv_obj_is_hidden(keyboard));
    show_settings(SETTINGS_LORA); render(); keyboard_sync_focus(); lv_group_focus_obj(region);
    physical_key(keys,LV_KEY_ENTER); render(); assert(lv_dropdown_is_open(region));
    physical_key(keys,LV_KEY_ESC); render(); assert(!lv_dropdown_is_open(region));
    lv_obj_send_event(lv_tabview_get_tab_button(tabview,2),LV_EVENT_CLICKED,NULL); render();
    keyboard_sync_focus(); lv_group_focus_obj(map_download_toggle); physical_key(keys,LV_KEY_ENTER); render();
    assert(!lv_obj_is_hidden(map_download_panel)); physical_key(keys,LV_KEY_ESC); render(); assert(lv_obj_is_hidden(map_download_panel));
    app_ui_destroy(); lv_indev_delete(keys); lv_indev_delete(pointer);
}
static void contacts_from_group_cases(lv_display_t * display) {
    const uint32_t peer = 0x2d1888e7;
    memset(&mock, 0, sizeof(mock));
    mock.self = 0xb715d37d;
    mock.active = mock.config_ready = true;
    mock.revision = mock.config_revision = 1;
    mock.primary_channel = 3; // Direct sends must use the actual primary channel.
    mock.channels[0].enabled = mock.channels[3].enabled = true;
    lv_display_set_resolution(display, 568, 1168);
    app_ui_create((mesh_backend_t *)&mock); render();
    show_chat_section(CHAT_DIRECT); render();
    assert(!strcmp(lv_label_get_text(chat_category_counts[1]), "0 contacts"));
    // Real failure: chat arrives, but no FromRadio.node_info has arrived for its sender.
    received(peer, MESH_BROADCAST_NODE, 0, "Group text from the other board"); render();
    assert(state.node_count == 0);
    assert(contains_text(chat_list_title, "Contacts (1)"));
    assert(contains_text(conversation_list, "!2d1888e7"));
    assert(!contains_text(conversation_list, "Group text from the other board"));
    assert(lv_obj_is_hidden(chat_category_badges[1])); // Group traffic isn't unread DM.
    received(peer, MESH_BROADCAST_NODE, 3, "Same sender, different channel"); render();
    assert(lv_obj_get_child_count(conversation_list) == 1);
    lv_indev_t * pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_read_cb(pointer, header_pointer_read);
    header_pointer_data = (lv_indev_data_t){.state=LV_INDEV_STATE_RELEASED};
    edit_text(contact_search, "2d1888"); render();
    header_click(pointer, lv_obj_get_child(conversation_list, 0));
    assert(active_chat >= 0 && chats[active_chat].peer == peer);
    assert(contains_text(channel_label, "!2d1888e7"));
    assert(!contains_text(log_list, "Group text from the other board"));
    unsigned before = sends;
    edit_text(input, "Private reply"); render();
    header_click(pointer, send_button);
    assert(sends == before + 1 && sent_to == peer && sent_channel == 3);
    assert(!*lv_textarea_get_text(input));
    received(peer, mock.self, 3, "Private response"); render();
    assert(contains_text(log_list, "Private response"));
    // Node metadata arriving later enriches the same contact without duplicating it.
    mock.node_count = 2;
    mock.nodes[0] = (mesh_node_t){.id=mock.self,.name="Local board"};
    mock.nodes[1] = (mesh_node_t){.id=peer,.name="Other board",.short_name="3b6e"};
    ++mock.revision; render();
    show_chat_section(CHAT_DIRECT); edit_text(contact_search, ""); render();
    assert(contains_text(chat_list_title, "Contacts (1)"));
    assert(contains_text(conversation_list, "Other board"));
    assert(!contains_text(conversation_list, "Local board"));
    // Group messages remain in their own channel after creating and using a contact.
    open_chat(ensure_chat(MESH_BROADCAST_NODE, 0)); render();
    assert(contains_text(log_list, "Group text from the other board"));
    assert(!contains_text(log_list, "Private reply") && !contains_text(log_list, "Private response"));
    lv_indev_delete(pointer);
    app_ui_destroy();
}

static void delivery_status_cases(lv_display_t * display) {
    memset(&mock, 0, sizeof(mock));
    mock.self=0x2d1888e7; mock.active=mock.config_ready=true; mock.revision=1;
    mock.channels[0].enabled=true;
    lv_display_set_resolution(display,568,1168);
    app_ui_create((mesh_backend_t *)&mock); render();
    int contact=ensure_chat(0xb715d37d,0); open_chat(contact); render();
    assert(prepared_peer==0xb715d37d && contains_text(channel_label,"Checking peer key"));
    assert(mesh_backend_send_on_channel((mesh_backend_t *)&mock,"Private test",0xb715d37d,0)); render();
    assert(contains_text(log_list,"Queued"));
    mock.key_exchange_count=1; mock.key_exchanges[0]=(mesh_key_exchange_t){0xb715d37d,MESH_KEY_WAITING};
    mock.messages[0].delivery=MESH_WAITING_KEY; ++mock.revision; render();
    assert(contains_text(log_list,"Getting peer key / not sent yet") && contains_text(channel_label,"Getting peer key"));
    capture("chat-getting-peer-key.ppm",display);
    lv_display_set_resolution(display,320,480); render(); check_controls(); check_navigation();
    mock.key_exchanges[0].status=MESH_KEY_TIMEOUT; mock.messages[0].delivery=MESH_NOT_SENT; ++mock.revision; render();
    assert(contains_text(channel_label,"Peer key unavailable") && contains_text(log_list,"Not sent / retry when ready"));
    lv_display_set_resolution(display,568,1168); render();
    mock.key_exchanges[0].status=MESH_KEY_READY;
    mock.messages[0].delivery=MESH_SENT; ++mock.revision; render();
    assert(contains_text(channel_label,"Peer key available"));
    assert(contains_text(log_list,"Accepted / delivery unconfirmed"));
    mock.messages[0].delivery=MESH_FAILED; mock.messages[0].routing_error=39; ++mock.revision; render();
    assert(contains_text(log_list,"Failed / peer public key missing"));
    assert(!contains_text(log_list,"Accepted / delivery unconfirmed"));
    capture("chat-missing-peer-key.ppm",display);
    mock.messages[0].routing_error=35; ++mock.revision; render();
    assert(contains_text(log_list,"Failed / peer cannot decrypt"));
    mock.messages[0].routing_error=5; ++mock.revision; render();
    assert(contains_text(log_list,"Unconfirmed / retry limit reached"));
    mock.messages[0].routing_error=0; mock.messages[0].delivery=MESH_ACKNOWLEDGED; ++mock.revision; render();
    assert(contains_text(log_list,"Peer acknowledged"));
    assert(!contains_text(log_list,"Failed /"));
    show_chat_section(CHAT_DIRECT); assert(prepared_peer==0);
    app_ui_destroy();
}

static void node_name_refresh_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock));
    mock.self=0x2d1888e7; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    mock.channels[0].enabled=true; mock.node_count=2;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="My device",.short_name="ME"};
    mock.nodes[1]=(mesh_node_t){.id=0xb715d37d,.name="Other board",.short_name="OLD"};
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    show_chat_section(CHAT_DIRECT); render();
    assert(lv_obj_get_child_count(conversation_list)==1);
    int contact=ensure_chat(0xb715d37d,0); open_chat(contact); render();
    assert(!strcmp(lv_label_get_text(chat_avatar),"OLD"));
    strcpy(mock.nodes[1].short_name,"NEW"); strcpy(mock.nodes[1].name,"Updated board"); ++mock.revision; render();
    assert(!strcmp(lv_label_get_text(chat_avatar),"NEW") && contains_text(chat_title,"Updated board"));
    assert(active_chat==contact && chats[contact].peer==0xb715d37d);
    chats_back(NULL); render();
    assert(lv_obj_get_child_count(conversation_list)==1 && contains_text(conversation_list,"NEW"));
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render();
    assert(contains_text(node_list,"NEW") && contains_text(node_list,"Updated board"));
    lv_obj_send_event(lv_obj_get_child(node_list,1),LV_EVENT_CLICKED,NULL); render();
    assert(selected_node==0xb715d37d && !strcmp(lv_label_get_text(node_detail_avatar),"NEW"));
    strcpy(mock.nodes[1].short_name,"LAST"); ++mock.revision; render();
    assert(!strcmp(lv_label_get_text(node_detail_avatar),"LAST"));
    // A background node update must not replace a local identity edit in progress.
    lv_tabview_set_active(tabview,3,LV_ANIM_OFF); show_settings(SETTINGS_DEVICE); render();
    edit_text(short_name,"DRAF"); render(); assert(radio_dirty);
    strcpy(mock.nodes[1].short_name,"NEXT"); ++mock.revision; render();
    assert(!strcmp(lv_textarea_get_text(short_name),"DRAF") && radio_dirty);
    assert(lv_tabview_get_tab_active(tabview)==3 && mock.config_revision==1);
    app_ui_destroy();
}

static void identity_prefill_cases(lv_display_t * display) {
    const mesh_config_t saved_config = mock_config;
    memset(&mock,0,sizeof(mock)); memset(&mock_config,0,sizeof(mock_config));
    strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4;
    mock_config.hops=3; mock_config.tx_enabled=true; strcpy(mock_config.key,"AQ==");
    strcpy(mock_config.name,"Meshtastic 3b6e"); strcpy(mock_config.short_name,"3b6e");
    mock.active=true; mock.identity_default=true; mock.revision=1;
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    assert(!strcmp(lv_textarea_get_text(short_name),"3b6e") && !radio_dirty); // No invented id while syncing.
    mock.self=0x2d1888e7; mock.config_ready=true; mock.config_revision=1; ++mock.revision;
    unsigned before_apply=applies; render();
    lv_tabview_set_active(tabview,3,LV_ANIM_OFF); show_settings(SETTINGS_DEVICE); render();
    assert(!strcmp(lv_textarea_get_text(node_name),"Meshtastic 88e7"));
    assert(!strcmp(lv_textarea_get_text(short_name),"88e7"));
    assert(radio_dirty && applies==before_apply && !strcmp(mock_config.short_name,"3b6e"));
    capture("identity-node-id-defaults.ppm",display);
    ++mock.config_revision; ++mock.revision; render(); // Background reads preserve the suggestion.
    assert(!strcmp(lv_textarea_get_text(short_name),"88e7") && applies==before_apply);
    lv_obj_send_event(start_button,LV_EVENT_CLICKED,NULL); render();
    assert(applies==before_apply+1 && !strcmp(applied_config.short_name,"88e7"));
    assert(!strcmp(applied_config.name,"Meshtastic 88e7"));
    mock_config=applied_config; mock.config_status=MESH_CONFIG_VERIFIED;
    ++mock.config_revision; ++mock.revision; render();
    assert(!radio_dirty && !strcmp(lv_textarea_get_text(short_name),"88e7"));
    app_ui_destroy();

    mock.identity_default=false; strcpy(mock_config.name,"Camp base"); strcpy(mock_config.short_name,"BASE");
    ++mock.config_revision; ++mock.revision; app_ui_create((mesh_backend_t *)&mock); render();
    assert(!strcmp(lv_textarea_get_text(node_name),"Camp base"));
    assert(!strcmp(lv_textarea_get_text(short_name),"BASE") && !radio_dirty);
    app_ui_destroy();
    mock.identity_default=true; mock.self=0x1234000a;
    strcpy(mock_config.name,"Meshtastic 3b6e"); strcpy(mock_config.short_name,"3b6e");
    ++mock.config_revision; ++mock.revision; app_ui_create((mesh_backend_t *)&mock); render();
    assert(!strcmp(lv_textarea_get_text(short_name),"000a")); // Keep leading zeroes.
    edit_text(node_name,"My choice"); edit_text(short_name,"USER");
    ++mock.config_revision; ++mock.revision; render();
    assert(!strcmp(lv_textarea_get_text(node_name),"My choice") && !strcmp(lv_textarea_get_text(short_name),"USER"));
    app_ui_destroy(); mock_config=saved_config;
}

static void first_setup_status_cases(lv_display_t * display) {
    const mesh_config_t saved_config=mock_config;
    memset(&mock,0,sizeof(mock));
    mock.self=0x2d1888e7; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    mock.config_status=MESH_CONFIG_ADJUSTED;
    snprintf(mock.config_detail,sizeof(mock.config_detail),"Device applied with adjustments: TX power 17 -> 13 dBm; Transmit off -> on");
    strcpy(mock_config.name,"Device"); strcpy(mock_config.short_name,"D001");
    mock_config.region=5; mock_config.power=13; mock_config.tx_enabled=true;
    lv_display_set_resolution(display,568,1168); app_ui_create((mesh_backend_t *)&mock); render();
    lv_tabview_set_active(tabview,3,LV_ANIM_OFF); show_settings(SETTINGS_LORA); render();
    assert(region_value(lv_dropdown_get_selected(region))==5 && lv_dropdown_get_selected(power)==13);
    assert(contains_text(radio_save_status,"TX power 17 -> 13 dBm") && contains_text(radio_save_status,"Transmit off -> on"));
    assert(!mock.error && !lv_obj_has_state(start_button,LV_STATE_DISABLED));
    capture("settings-first-region-adjusted.ppm",display);
    for(unsigned small=0;small<2;++small) {
        lv_display_set_resolution(display,small?480:320,small?320:480); render();
        check_navigation(); check_inside(start_button,pages[3]); check_inside(radio_save_status,pages[3]);
    }
    mock.config_status=MESH_CONFIG_MISMATCH; mock.error=true;
    strcpy(mock.config_detail,"Device readback differs: Region 5 -> 4"); ++mock.revision; render();
    assert(contains_text(radio_save_status,"Region 5 -> 4"));
    show_settings(SETTINGS_DEVICE); edit_text(short_name,"USER"); render();
    assert(contains_text(radio_save_status,"Unsaved changes") && contains_text(radio_save_status,"Region 5 -> 4"));
    strcpy(mock.config_detail,"Device readback differs: Region 5 -> 4; Modem preset 0 -> 3; Channel number 0 -> 19; TX power 17 -> 13 dBm; Transmit off -> on; Node name differs; Channel name differs");
    ++mock.revision; render();
    lv_obj_t * details=lv_obj_get_parent(radio_save_status);
    assert(lv_obj_get_scroll_bottom(details)>0);
    lv_area_t apply_before; lv_obj_get_coords(start_button,&apply_before);
    lv_obj_scroll_to_y(details,lv_obj_get_scroll_bottom(details),LV_ANIM_OFF); render();
    assert(lv_obj_get_scroll_y(details)>0 && contains_text(radio_save_status,"Channel name differs"));
    lv_area_t apply_after; lv_obj_get_coords(start_button,&apply_after);
    assert(apply_before.y1==apply_after.y1 && apply_before.y2==apply_after.y2);
    check_navigation(); check_inside(details,pages[3]); check_inside(start_button,pages[3]);
    strcpy(mock.config_detail,"Device readback differs: Short name differs"); ++mock.revision; render();
    assert(lv_obj_get_scroll_y(details)==0 && contains_text(radio_save_status,"Short name differs"));
    app_ui_destroy(); mock_config=saved_config;
}

static void history_ui_cases(lv_display_t * display) {
    memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.revision=1; mock.history_generation=1;
    lv_display_set_resolution(display,568,1168);
    for(unsigned i=0;i<105;++i) {
        char text[48]; snprintf(text,sizeof(text),"Saved history %03u",i);
        received(0xaf903b6e,mock.self,0,text);
        mock.messages[i].read=true;
    }
    received(0x87654321,mock.self,0,"A different unread conversation");
    // All history is visible before a daemon is online. Restored read flags survive UI reconstruction.
    app_ui_create((mesh_backend_t *)&mock); render();
    assert(!strcmp(lv_label_get_text(chat_category_badges[1]),"1"));
    open_chat(ensure_chat(0xaf903b6e,0)); render();
    assert(contains_text(log_list,"Saved history 104") && contains_text(log_list,"Saved history 065"));
    assert(!contains_text(log_list,"Saved history 064") && contains_text(log_list,"Earlier messages"));
    assert(!contains_text(log_list,"A different unread conversation"));
    assert(lv_obj_get_child_count(log_list)<90); check_controls(); check_navigation();
    lv_obj_scroll_to_y(log_list,0,LV_ANIM_OFF); render();
    lv_obj_t * earlier=lv_obj_get_child(log_list,0);
    lv_obj_send_event(earlier,LV_EVENT_CLICKED,NULL); render();
    assert(contains_text(log_list,"Saved history 025") && !contains_text(log_list,"Saved history 024"));
    assert(!follow_messages && lv_obj_get_scroll_y(log_list)>0); // Prepend keeps the reading position.
    lv_obj_scroll_to_y(log_list,0,LV_ANIM_OFF); render();
    lv_obj_send_event(lv_obj_get_child(log_list,0),LV_EVENT_CLICKED,NULL); render();
    assert(contains_text(log_list,"Saved history 000") && !contains_text(log_list,"Earlier messages"));
    assert(lv_obj_get_scroll_y(log_list)>0);
    show_chat_section(CHAT_DIRECT); open_chat(ensure_chat(0x87654321,0)); render();
    assert(mock.messages[105].read && lv_obj_is_hidden(chat_category_badges[1]));
    app_ui_destroy(); app_ui_create((mesh_backend_t *)&mock); render();
    assert(lv_obj_is_hidden(chat_category_badges[1]));
    mock.history_error=true; strcpy(mock.history_detail,"Chat history could not be saved. Check storage."); ++mock.revision; render();
    assert(contains_text(notice,"Chat history could not be saved"));
    // Switching endpoints must clear per-conversation UI state and drafts as well as records.
    open_chat(ensure_chat(0xaf903b6e,0)); render(); lv_textarea_set_text(input,"Old device draft");
    memset(mock.messages,0,sizeof(mock.messages)); mock.message_count=mock.message_sequence=0;
    ++mock.history_generation; ++mock.revision; render();
    assert(active_chat==-1 && chat_count==0 && !lv_textarea_get_text(input)[0]);
    app_ui_destroy();
}

static void clear_chat_ui_cases(lv_display_t * display) {
    const int sizes[][2]={{568,1168},{1232,568},{320,480},{480,320}};
    for(unsigned s=0;s<sizeof(sizes)/sizeof(sizes[0]);++s) {
        memset(&mock,0,sizeof(mock)); mock.self=0x12345678; mock.revision=mock.history_generation=1;
        mock.channels[3].enabled=true; strcpy(mock.channels[3].name,"Team");
        mock.node_count=2;
        mock.nodes[0]=(mesh_node_t){.id=0xaf903b6e,.name="Same contact name",.battery=-1};
        mock.nodes[1]=(mesh_node_t){.id=0x87654321,.name="Same contact name",.battery=-1};
        received(0xaf903b6e,mock.self,0,"Clear old DM");
        received(0xaf903b6e,mock.self,3,"Clear old DM on another channel");
        received(0x87654321,mock.self,0,"Keep other contact");
        received(0xaf903b6e,MESH_BROADCAST_NODE,3,"Clear group three");
        received(0xaf903b6e,MESH_BROADCAST_NODE,2,"Keep group two");
        received(mock.self,0xaf903b6e,0,"Keep sending"); mock.messages[5].delivery=MESH_QUEUED;
        lv_display_set_resolution(display,sizes[s][0],sizes[s][1]);
        lv_indev_t * pointer=lv_indev_create(); lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
        lv_indev_set_display(pointer,display); lv_indev_set_read_cb(pointer,header_pointer_read); lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
        lv_indev_t * keys=lv_indev_create(); lv_indev_set_type(keys,LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_display(keys,display); lv_indev_set_read_cb(keys,physical_key_read); lv_indev_set_mode(keys,LV_INDEV_MODE_EVENT);
        header_pointer_data=(lv_indev_data_t){.state=LV_INDEV_STATE_RELEASED};
        physical_key_data=(lv_indev_data_t){.state=LV_INDEV_STATE_RELEASED};
        app_ui_create((mesh_backend_t *)&mock); render();
        open_chat(ensure_chat(0xaf903b6e,0)); render();
        check_inside(chat_options,pages[0]); check_controls();
        unsigned before=clear_calls;
        header_click(pointer,chat_options); assert(!lv_obj_is_hidden(chat_actions_overlay));
        header_click(pointer,chat_menu_cancel); assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        assert(!lv_obj_is_hidden(chat_clear_panel) && contains_text(chat_clear_target,"!af903b6e"));
        check_inside(chat_clear_panel,screen); check_inside(chat_clear_confirm,chat_clear_panel); check_inside(chat_clear_cancel,chat_clear_panel);
        for(uint32_t i=0;i<lv_group_get_obj_count(group);++i)
            assert(object_within(lv_group_get_obj_by_index(group,i),chat_clear_panel));
        header_click(pointer,chat_clear_cancel); assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        header_click(pointer,chat_options); physical_key(keys,LV_KEY_ESC); render();
        assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        header_click(pointer,chat_options); header_click_at(pointer,2,2);
        assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        uint32_t through=mock.message_sequence;
        received(0xaf903b6e,mock.self,0,"Keep arrival during confirmation"); render();
        assert(!mock.messages[6].read); // The modal must not mark covered messages as read.
        if(s==0) capture("chat-clear-confirm-portrait.ppm",display);
        if(s==3) capture("chat-clear-confirm-small-landscape.ppm",display);
        mock_history_hold_save=true;
        header_click(pointer,chat_clear_confirm);
        assert(clear_calls==before+1 && cleared_peer==0xaf903b6e && cleared_through==through);
        assert(mock.message_count==5 && !contains_text(log_list,"Clear old DM"));
        assert(contains_text(log_list,"Keep sending") && contains_text(log_list,"Keep arrival during confirmation"));
        assert(contains_text(chat_clear_title,"Saving") && !contains_text(chat_clear_title,"Chat cleared"));
        mock.history_error=true; strcpy(mock.history_detail,"Chat history could not be saved. Check storage."); ++mock.revision; render();
        assert(contains_text(chat_clear_title,"not saved"));
        // Closing the result cannot hide a storage failure while the daemon is online.
        mock.active=mock.config_ready=true; ++mock.revision;
        header_click(pointer,chat_clear_cancel);
        assert(!lv_obj_is_hidden(notice) && contains_text(notice,"could not be saved"));
        // Retry success is observed even without a message revision change.
        mock.history_error=false; mock.history_saved_revision=mock.history_revision; ++mock.revision; render();
        mock_history_hold_save=false;
        received(0xaf903b6e,mock.self,0,"Clear after storage recovered"); render();
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        mock_history_hold_save=true; header_click(pointer,chat_clear_confirm);
        assert(contains_text(chat_clear_title,"Saving"));
        mock.history_saved_revision=mock.history_revision; render();
        assert(contains_text(chat_clear_title,"Chat cleared") && contains_text(chat_clear_text,"Kept 1"));
        mock_history_hold_save=false;
        before=clear_calls-1;
        lv_obj_send_event(chat_clear_confirm,LV_EVENT_CLICKED,NULL); // Ignore repeated activation after success.
        assert(clear_calls==before+1);
        header_click(pointer,chat_clear_cancel); assert(lv_obj_is_hidden(chat_actions_overlay));
        open_chat(ensure_chat(MESH_BROADCAST_NODE,3)); render();
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        assert(contains_text(chat_clear_target,"Channel 3"));
        header_click(pointer,chat_clear_confirm); header_click(pointer,chat_clear_cancel);
        assert(cleared_peer==MESH_BROADCAST_NODE && cleared_channel==3 && mock.message_count==3);
        assert(contains_text(log_list,"Channel conversation"));
        header_click(pointer,chat_options); assert(lv_obj_has_state(chat_menu_clear,LV_STATE_DISABLED));
        header_click(pointer,chat_menu_cancel);
        open_chat(ensure_chat(MESH_BROADCAST_NODE,2)); render();
        assert(contains_text(log_list,"Keep group two"));
        // Navigation and endpoint switches invalidate an open destructive confirmation.
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        before=clear_calls; open_chat(ensure_chat(0x87654321,0)); render();
        assert(lv_obj_is_hidden(chat_actions_overlay));
        lv_obj_send_event(chat_clear_confirm,LV_EVENT_CLICKED,NULL); assert(clear_calls==before);
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        ++mock.history_generation; ++mock.revision; render();
        assert(lv_obj_is_hidden(chat_actions_overlay) && active_chat==-1);
        lv_obj_send_event(chat_clear_confirm,LV_EVENT_CLICKED,NULL); assert(clear_calls==before);
        // Destroy/recreate while the result dialog is open; it must not leak
        // save progress or confirmation state into the next UI instance.
        open_chat(ensure_chat(0x87654321,0)); render();
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear); header_click(pointer,chat_clear_confirm);
        assert(contains_text(chat_clear_title,"Chat cleared"));
        app_ui_destroy();
        mock.history_revision=mock.history_saved_revision=0;
        app_ui_create((mesh_backend_t *)&mock); render();
        open_chat(ensure_chat(MESH_BROADCAST_NODE,2)); render();
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear); render();
        assert(contains_text(chat_clear_title,"Clear this chat?"));
        before=clear_calls;
        physical_key(keys,LV_KEY_ENTER); render(); // Cancel is the safe initial keyboard focus.
        assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        header_click(pointer,chat_options); header_click(pointer,chat_menu_clear);
        lv_display_set_resolution(display,sizes[s][1],sizes[s][0]); render();
        assert(lv_obj_is_hidden(chat_actions_overlay) && clear_calls==before);
        app_ui_destroy(); lv_indev_delete(pointer); lv_indev_delete(keys);
    }
}
int main(void) {
    lv_init(); lv_display_t * display = lv_display_create(568, 1168);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, draw, NULL, sizeof(draw), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(display, flush);
    if(getenv("MESHTASTIC_TEST_CLEAR_ONLY")) {
        strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403;
        clear_chat_ui_cases(display); lv_display_delete(display); lv_deinit(); return 0;
    }
    if(getenv("MESHTASTIC_TEST_CONTACTS_ONLY")) {
        strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=3; mock_config.tx_enabled=true;
        contacts_from_group_cases(display); lv_display_delete(display); lv_deinit(); return 0;
    }
    if(getenv("MESHTASTIC_TEST_CLICKS_ONLY")) {
        strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=3; mock_config.tx_enabled=true;
        click_refresh_cases(display); lv_display_delete(display); lv_deinit(); return 0;
    }
    if(getenv("MESHTASTIC_TEST_NAVIGATION_ONLY")) {
        strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=3; mock_config.tx_enabled=true;
        navigation_cases(display); lv_display_delete(display); lv_deinit(); return 0;
    }
    if(getenv("MESHTASTIC_TEST_DROPDOWNS_ONLY")) {
        strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=3; mock_config.tx_enabled=true;
        settings_dropdown_cases(display); lv_display_delete(display); lv_deinit(); return 0;
    }
    mock.self=0x12345678; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1; mock.primary_channel=3;
    mock.channels[3].enabled=true; strcpy(mock.channels[3].name,"LongFast");
    mock.channels[2].enabled=true; strcpy(mock.channels[2].name,"Team");
    mock.node_count=3;
    mock.nodes[0]=(mesh_node_t){.id=mock.self,.name="My device",.short_name="ME",.battery=101};
    mock.nodes[1]=(mesh_node_t){.id=0xaf903b6e,.name="Trail team",.short_name="3b6e",.battery=85};
    mock.nodes[2]=(mesh_node_t){.id=0x87654321,.name="Trail team",.short_name="4321",.battery=70};
    strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=3; mock_config.tx_enabled=true;
    received(0xaf903b6e,MESH_BROADCAST_NODE,3,"Good morning, everyone.");
    received(0xaf903b6e,mock.self,0,"Are you near the trail entrance?");
    received(0x87654321,mock.self,0,"Second contact, separate conversation.");
    received(0xaf903b6e,MESH_BROADCAST_NODE,2,"Team channel only.");
    app_ui_create((mesh_backend_t *)&mock); render();
    assert(active_chat==-1 && chat_count==4);
    mock.config_ready=false; ++mock.revision; strcpy(mock.connection_detail,"TCP connected; reading device settings"); render();
    assert(!strcmp(lv_label_get_text(header_status),"Syncing"));
    assert(lv_obj_has_state(start_button,LV_STATE_DISABLED));
    strcpy(mock.last_connection_error,"Settings sync timed out after 15s; missing: device");
    mock.active=false; mock.busy=true; ++mock.revision; render();
    assert(!strcmp(lv_label_get_text(header_status),"Linking"));
    assert(contains_text(radio_hint,"missing: device"));
    mock.busy=false; mock.active=mock.config_ready=true; mock.last_connection_error[0]=0; ++mock.revision; render();
    assert(!strcmp(lv_label_get_text(header_status),"Online"));
    assert(chat_section==CHAT_HOME && !lv_obj_is_hidden(chat_home) && lv_obj_is_hidden(chat_list_page));
    assert(!strcmp(lv_label_get_text(chat_category_counts[0]),"2 channels"));
    assert(!strcmp(lv_label_get_text(chat_category_counts[1]),"2 contacts"));
    assert(!strcmp(lv_label_get_text(chat_category_badges[0]),"2") && !strcmp(lv_label_get_text(chat_category_badges[1]),"2"));
    capture("chat-home-portrait.ppm",display); capture("chat-list-portrait.ppm",display);
    /* Clicking the row's child icon must navigate too; opening a category must not mark messages read. */
    lv_obj_send_event(lv_obj_get_child(chat_category_buttons[0],0),LV_EVENT_CLICKED,NULL); render(); check_navigation();
    assert(chat_section==CHAT_CHANNELS && lv_obj_is_hidden(chat_home) && !lv_obj_is_hidden(chat_list_page));
    assert(lv_obj_get_child_count(conversation_list)==2 && lv_obj_is_hidden(contact_search));
    assert(contains_text(conversation_list,"Team") && contains_text(conversation_list,"LongFast") && !contains_text(conversation_list,"Trail team"));
    assert(!strcmp(lv_label_get_text(chat_category_badges[0]),"2"));
    capture("chat-channels-portrait.ppm",display);
    chats_back(NULL); render();
    assert(chat_section==CHAT_HOME && !lv_obj_is_hidden(chat_home));
    lv_obj_send_event(chat_category_buttons[1],LV_EVENT_CLICKED,NULL); render(); check_navigation();
    assert(chat_section==CHAT_DIRECT && !lv_obj_is_hidden(contact_search));
    assert(lv_obj_get_child_count(conversation_list)==2 && !contains_text(conversation_list,"LongFast") && !contains_text(conversation_list,"Team channel"));
    assert(contains_text(conversation_list,"!af903b6e") && contains_text(conversation_list,"!87654321"));
    capture("chat-direct-list-portrait.ppm",display);
    int group_chat=ensure_chat(MESH_BROADCAST_NODE,3), alice=ensure_chat(0xaf903b6e,0), bob=ensure_chat(0x87654321,0);
    open_chat(group_chat); render();
    assert(contains_text(log_list,"Good morning") && !contains_text(log_list,"trail entrance"));
    lv_textarea_set_text(input,"Group draft stays here");
    open_chat(alice); render();
    assert(!*lv_textarea_get_text(input));
    assert(contains_text(log_list,"trail entrance") && !contains_text(log_list,"Good morning") && !contains_text(log_list,"Second contact"));
    assert(mesh_chat_unread(&chats[alice],&state)==0 && mesh_chat_unread(&chats[bob],&state)==1);
    lv_textarea_set_text(input,"Yes, I will be there in five minutes.");
    lv_obj_send_event(send_button,LV_EVENT_CLICKED,NULL); render();
    assert(sends==1 && sent_to==0xaf903b6e && sent_channel==3 && !*lv_textarea_get_text(input));
    assert(!chats[alice].draft[0] && !strcmp(lv_label_get_text(byte_label),"0 / 220 bytes") && lv_obj_has_state(send_button,LV_STATE_DISABLED));
    capture("chat-direct-portrait.ppm",display); check_controls();
    open_chat(group_chat); render(); assert(!strcmp(lv_textarea_get_text(input),"Group draft stays here"));
    lv_obj_send_event(send_button,LV_EVENT_CLICKED,NULL); render(); assert(sends==2 && sent_to==MESH_BROADCAST_NODE && sent_channel==3);
    assert(!contains_text(log_list,"five minutes"));
    open_chat(alice); assert(!*lv_textarea_get_text(input)); lv_textarea_set_text(input,"Direct draft");
    const int sizes[][2]={{1232,568},{568,1168},{480,320},{320,480}};
    for(size_t i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i) {
        lv_display_set_resolution(display,sizes[i][0],sizes[i][1]); render(); check_controls();
        assert(!strcmp(lv_textarea_get_text(input),"Direct draft"));
        if(i==0) {
            capture("chat-direct-landscape.ppm",display);
            chats_back(NULL); render(); check_navigation(); capture("chat-direct-list-landscape.ppm",display);
            chats_back(NULL); render(); check_navigation(); capture("chat-home-landscape.ppm",display);
            lv_obj_send_event(chat_category_buttons[0],LV_EVENT_CLICKED,NULL); render(); check_navigation();
            capture("chat-channels-landscape.ppm",display);
            open_chat(alice); render(); assert(!strcmp(lv_textarea_get_text(input),"Direct draft"));
        }
        lv_obj_send_event(input,LV_EVENT_CLICKED,NULL); render();
        assert(!lv_obj_is_hidden(keyboard));
        check_controls();
        if(i==1) capture("chat-keyboard-portrait.ppm",display);
        lv_obj_send_event(lv_tabview_get_tab_button(tabview,1),LV_EVENT_CLICKED,NULL); render();
        assert(lv_obj_is_hidden(keyboard));
        lv_tabview_set_active(tabview,0,LV_ANIM_OFF); render();
        lv_obj_send_event(input,LV_EVENT_CLICKED,NULL); render(); chats_back(NULL); render();
        assert(lv_obj_is_hidden(keyboard) && active_chat==-1);
        assert(chat_section==CHAT_DIRECT && !lv_obj_is_hidden(chat_list_page) && lv_obj_is_hidden(chat_home)); check_navigation();
        chats_back(NULL); render(); assert(chat_section==CHAT_HOME && !lv_obj_is_hidden(chat_home)); check_navigation();
        open_chat(alice); render(); assert(!strcmp(lv_textarea_get_text(input),"Direct draft"));
    }
    lv_display_set_resolution(display,568,1168); render();
    lv_tabview_set_active(tabview,1,LV_ANIM_OFF); render();
    lv_obj_t * second_card=lv_obj_get_child(node_list,2); lv_obj_send_event(second_card,LV_EVENT_CLICKED,NULL); render();
    assert(selected_node==0x87654321 && lv_tabview_get_tab_active(tabview)==1);
    assert(!lv_obj_is_hidden(node_detail_page) && !strcmp(lv_label_get_text(node_values[NODE_ID]),"!87654321"));
    lv_obj_send_event(node_message_button,LV_EVENT_CLICKED,NULL); render();
    assert(active_chat==bob && lv_tabview_get_tab_active(tabview)==0 && !*lv_textarea_get_text(input));
    assert(contains_text(log_list,"Second contact") && !contains_text(log_list,"trail entrance"));
    chats_back(NULL); render(); received(0xaf903b6e,mock.self,0,"One new direct message."); render();
    assert(mesh_chat_unread(&chats[alice],&state)==1);
    assert(!strcmp(lv_label_get_text(chat_category_badges[1]),"1"));
    /* Returning to a category restores its scroll offset and never leaks the other category's rows. */
    for(unsigned i=0;i<12;++i) assert(ensure_chat(0x23450000+i,0)>=0);
    render_conversations(); render(); lv_obj_scroll_to_y(conversation_list,180,LV_ANIM_OFF); render();
    int32_t direct_scroll=lv_obj_get_scroll_y(conversation_list); assert(direct_scroll>0);
    open_chat(alice); render(); chats_back(NULL); render();
    assert(lv_obj_get_scroll_y(conversation_list)==direct_scroll && !contains_text(conversation_list,"LongFast"));
    chats_back(NULL); render();
    lv_obj_send_event(chat_category_buttons[0],LV_EVENT_CLICKED,NULL); render(); assert(lv_obj_get_scroll_y(conversation_list)==0);
    chats_back(NULL); render(); lv_obj_send_event(chat_category_buttons[1],LV_EVENT_CLICKED,NULL); render();
    assert(lv_obj_get_scroll_y(conversation_list)==direct_scroll);
    lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
    map_center_valid=false; lv_dropdown_set_selected(map_download_scope,0); map_download_clicked(NULL); render();
    assert(download_min==10 && download_max==15 && download_bounds[2]-download_bounds[0]<0.11);
    assert(download_bounds[3]-download_bounds[1]<0.10 && map_center_valid);
    mock_download.downloaded=20; mock_download.completed=22; mock_download.failed=2;
    mock_download.bytes=200000; mock_download.bytes_per_second=10000; mock_download.remaining_seconds=90;
    lv_tick_inc(2100); render();
    assert(map_displayed_tiles==20);
    assert(contains_text(map_download_status,"20/121 ready") && contains_text(map_download_status,"2 failed"));
    map_download_panel_clicked(NULL); render();
    capture("map-download-portrait.ppm",display);
    close_map_download();
    mock_download.active=false; render();
    lv_dropdown_set_selected(map_download_scope,1); map_download_clicked(NULL); render();
    assert(download_max==13 && download_bounds[2]-download_bounds[0]>0.9);
    mock_download.active=false; render();
    lv_dropdown_set_selected(map_download_scope,2); map_download_clicked(NULL); render();
    assert(download_max==15 && download_bounds[2]-download_bounds[0]>0.9);
    double saved_lat=map_center_lat, saved_lon=map_center_lon;
    unsigned saved_zoom=map_zoom;
    app_ui_destroy(); mock_download.active=false;
    map_center_lat=map_center_lon=0; map_zoom=12;
    app_ui_create((mesh_backend_t *)&mock); render();
    /* The mock has no downloaded street files; keep the saved location and use the bundled overview. */
    assert(map_center_valid && map_center_lat==saved_lat && map_center_lon==saved_lon && map_zoom==saved_zoom);
    assert(lv_dropdown_get_selected(map_download_scope)==2);
    map_fit_clicked(NULL); assert(map_center_lat==saved_lat && map_center_lon==saved_lon);
    app_ui_destroy();
    memset(mock.channels,0,sizeof(mock.channels)); mock.message_count=0; mock.message_sequence=0; mock.node_count=0;
    mock.active=mock.config_ready=false; ++mock.revision; app_ui_create((mesh_backend_t *)&mock); render();
    assert(chat_section==CHAT_HOME && !strcmp(lv_label_get_text(chat_category_counts[0]),"0 channels"));
    assert(lv_obj_is_hidden(chat_category_badges[0]) && lv_obj_is_hidden(chat_category_badges[1]));
    lv_obj_send_event(chat_category_buttons[0],LV_EVENT_CLICKED,NULL); render();
    assert(contains_text(conversation_list,"Channels appear after device settings"));
    chats_back(NULL); lv_obj_send_event(chat_category_buttons[1],LV_EVENT_CLICKED,NULL); render();
    assert(contains_text(conversation_list,"Contacts appear when nodes are received"));
    app_ui_destroy(); delivery_status_cases(display); first_setup_status_cases(display); identity_prefill_cases(display); node_name_refresh_cases(display); contacts_from_group_cases(display); click_refresh_cases(display); navigation_cases(display); settings_dropdown_cases(display); review_cases(display); map_cases(display); settings_cases(display); header_cases(display); map_layout_cases(display); keyboard_cases(display); map_boundary_cases(display); history_ui_cases(display); clear_chat_ui_cases(display); lv_display_delete(display); lv_deinit();
    puts("Contacts, node details, chat, map, settings navigation/save, portrait/landscape and keyboard checks passed");
    return 0;
}
