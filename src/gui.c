
/*
 * gui.c
 * Asoura - Intelligent Olive Press Simulation
 * Interactive virtual olive press - OpenGL production floor.
 */

#include <GL/freeglut.h>
#include <png.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <math.h>

#include "common.h"
#include "config.h"
#include "telemetry.h"

#define WIDTH 1280
#define HEIGHT 800
#define MAX_WORKERS 32
#define MAX_RECORDS 4096
#define MAX_ALERTS 128

typedef struct {
    float r, g, b;
} Color;

static const Color IVORY = {0.973f, 0.961f, 0.922f};
static const Color OLIVE = {0.204f, 0.255f, 0.055f};
static const Color LEAF = {0.467f, 0.545f, 0.259f};
static const Color GOLD = {0.788f, 0.627f, 0.216f};
static const Color OIL = {0.580f, 0.620f, 0.157f};     // fresh olive oil green
static const Color DARK = {0.133f, 0.157f, 0.125f};
static const Color WHITE = {1.0f, 1.0f, 1.0f};
static const Color GRAY = {0.36f, 0.39f, 0.34f};
static const Color LIGHT = {0.89f, 0.90f, 0.85f};
static const Color RED = {0.75f, 0.20f, 0.18f};

static const char *stage_names[NUM_STAGES] = {
    "Reception",
    "Cleaning",
    "Washing",
    "Crushing",
    "Malaxation",
    "Pressing"
};

static const char *tabs[] = {
    "Factory", "Batches", "Timing",
    "Quality Control", "Alarms", "Production", "System"
};

typedef struct {
    pid_t pid;
    StageId stage;
    int batch;
    int active;
    int paused;
    int exited;
    int exit_status;
} Worker;

typedef struct {
    int batch;
    int container;
    StageId stage;
    pid_t pid;

    double start;
    double end;
    double pause_start;
    double paused_ms;

    int has_start;
    int has_end;
    int dropped;
    int sent, received;
    TelemetryEvent reading;
} TimingRecord;

typedef struct {
    int batch;
    StageId stage;
    double time;
    char message[96];
} AlertRecord;

typedef struct {
    int available;
    int completed;
    int batch;
    int abnormal;

    float temperature;
    float pressure;
    int reported_ms;

    double total_observed_ms;
    int timed_records;
} StageMonitor;

static Config cfg;
static GuiStatus status;

static Worker workers[MAX_WORKERS];
static TimingRecord records[MAX_RECORDS];
static AlertRecord alerts[MAX_ALERTS];
static StageMonitor monitors[NUM_STAGES];

static int worker_count = 0;
static int container_known, container_id, container_empty;
static float container_initial, container_remaining;
static int system_state;
static char system_message[96] = "Waiting for supervisor";
static char qc_message[96] = "Waiting for QC";
static unsigned long events_received, publisher_drops;
static struct { pid_t pid; unsigned long drops; } publishers[64];
static int publisher_count;
static double frozen_ms, last_event_ms, last_status_ms;
static int supervisor_seen;
static int stop_sent;
static pid_t supervisor_pid;
static double view_now(void);

static int record_count = 0;
static int alert_count = 0;

static int telemetry_fd = -1;
static int gui_fd = -1;

static int have_status = 0;
static int belt_state = -1;
static int selected_tab = 0;
static int selected_batch = -1;
static int selected_stage = 0;
static int inspector = 0;
static int per_batch_chart = 0;
static int window_width = WIDTH;
static int window_height = HEIGHT;

static int observed_completions = 0;
static double oil_history[MAX_RECORDS], oil_times[MAX_RECORDS];
static int incomplete_events = 0;

static double initial_total = 0.0;
static double oil_total = 0.0;
static double debris_total = 0.0;
static double vegetable_water_total = 0.0;
static double pomace_total = 0.0;
static double wash_water_total = 0.0;

static double first_event_ms = -1.0;
static GLuint logo_texture = 0;

static volatile sig_atomic_t stop_requested = 0;

/* Time and signal handling */

static double monotonic_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;

    return ts.tv_sec * 1000.0 +
           ts.tv_nsec / 1000000.0;
}

static double view_now(void) { return frozen_ms > 0 ? frozen_ms : monotonic_ms(); }

static void on_shutdown(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/* Drawing primitives */

static void color(Color c)
{
    glColor3f(c.r, c.g, c.b);
}

static void rect(float x, float y,
                 float w, float h, Color c)
{
    color(c);

    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

static void line(float x1, float y1,
                 float x2, float y2, Color c)
{
    color(c);

    glBegin(GL_LINES);
    glVertex2f(x1, y1);
    glVertex2f(x2, y2);
    glEnd();
}

static void circle(float x, float y,
                   float radius, Color c)
{
    color(c);

    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x, y);

    for (int i = 0; i <= 32; i++) {
        float a = i * 6.2831853f / 32.0f;

        glVertex2f(
            x + cosf(a) * radius,
            y + sinf(a) * radius
        );
    }

    glEnd();
}

static void text(float x, float y,
                 Color c, void *font,
                 const char *fmt, ...)
{
    char buffer[256];
    va_list args;

    va_start(args, fmt);
    vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);

    color(c);
    glRasterPos2f(x, y);

    for (const char *p = buffer; *p; p++)
        glutBitmapCharacter(font, *p);
}

static void panel(float x, float y,
                  float w, float h)
{
    rect(x + 2, y + 3, w, h, LIGHT);
    rect(x, y, w, h, WHITE);
}

static void heading(float x, float y,
                    const char *label)
{
    text(x, y, OLIVE,
         GLUT_BITMAP_HELVETICA_18,
         "%s", label);
}

/* Original PNG logo */

static GLuint load_logo(const char *path)
{
    png_image image;
    memset(&image, 0, sizeof image);

    image.version = PNG_IMAGE_VERSION;

    if (!png_image_begin_read_from_file(&image, path)) {
        fprintf(stderr, "GUI: cannot load logo: %s\n", path);
        return 0;
    }

    image.format = PNG_FORMAT_RGBA;

    unsigned char *pixels = malloc(PNG_IMAGE_SIZE(image));

    if (!pixels) {
        png_image_free(&image);
        return 0;
    }

    if (!png_image_finish_read(&image, NULL, pixels, 0, NULL)) {
        free(pixels);
        png_image_free(&image);
        return 0;
    }

    GLuint texture;

    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);

    glTexParameteri(GL_TEXTURE_2D,
                    GL_TEXTURE_MIN_FILTER, GL_LINEAR);

    glTexParameteri(GL_TEXTURE_2D,
                    GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA,
        image.width, image.height,
        0, GL_RGBA, GL_UNSIGNED_BYTE, pixels
    );

    free(pixels);
    png_image_free(&image);

    return texture;
}

static void draw_logo(float x, float y, float size)
{
    if (!logo_texture)
        return;

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, logo_texture);
    color(WHITE);

    glBegin(GL_QUADS);

    glTexCoord2f(0, 0);
    glVertex2f(x, y);

    glTexCoord2f(1, 0);
    glVertex2f(x + size, y);

    glTexCoord2f(1, 1);
    glVertex2f(x + size, y + size);

    glTexCoord2f(0, 1);
    glVertex2f(x, y + size);

    glEnd();

    glDisable(GL_TEXTURE_2D);
}

/* Runtime telemetry model */

static Worker *get_worker(pid_t pid, StageId stage)
{
    for (int i = 0; i < worker_count; i++)
        if (workers[i].pid == pid)
            return &workers[i];

    if (worker_count >= MAX_WORKERS)
        return NULL;

    Worker *w = &workers[worker_count++];

    memset(w, 0, sizeof *w);

    w->pid = pid;
    w->stage = stage;
    w->batch = -1;

    return w;
}

static TimingRecord *get_record(
    const TelemetryEvent *e)
{
    for (int i = record_count - 1; i >= 0; i--) {
        TimingRecord *r = &records[i];

        if (r->batch == e->batch_id &&
            r->stage == e->stage &&
            r->pid == e->worker_pid)
            return r;
    }

    if (record_count >= MAX_RECORDS) {
        incomplete_events++;
        return NULL;
    }

    TimingRecord *r = &records[record_count++];

    memset(r, 0, sizeof *r);

    r->batch = e->batch_id;
    r->container = e->container_id;
    r->stage = e->stage;
    r->pid = e->worker_pid;

    return r;
}

static void add_alert(
    const TelemetryEvent *e,
    const char *message)
{
    if (alert_count == MAX_ALERTS) {
        memmove(
            alerts,
            alerts + 1,
            (MAX_ALERTS - 1) * sizeof alerts[0]
        );

        alert_count--;
    }

    AlertRecord *a = &alerts[alert_count++];

    a->batch = e->batch_id;
    a->stage = e->stage;
    a->time = e->timestamp_ms;

    snprintf(a->message, sizeof a->message,
             "%s", message);
}

static void update_readings(const TelemetryEvent *e)
{
    StageMonitor *m = &monitors[e->stage];

    m->available = 1;
    m->batch = e->batch_id;
    m->temperature = e->temperature_c;
    m->pressure = e->pressure_bar;
    m->reported_ms = e->reported_time_ms;
    m->abnormal = 0;

    if (!isfinite(e->temperature_c) ||
        e->temperature_c < cfg.temp_c[e->stage].min ||
        e->temperature_c > cfg.temp_c[e->stage].max) {

        m->abnormal = 1;

    }

    if (!isfinite(e->pressure_bar) ||
        e->pressure_bar < cfg.pressure_bar[e->stage].min ||
        e->pressure_bar > cfg.pressure_bar[e->stage].max) {

        m->abnormal = 1;

    }

    if (e->reported_time_ms < 0 ||
        e->reported_time_ms >
        cfg.stage_time_ms[e->stage].max) {

        m->abnormal = 1;

    }
}

static void handle_event(const TelemetryEvent *e)
{
    if (!isfinite(e->timestamp_ms) || e->timestamp_ms < 0) return;
    if (first_event_ms < 0) first_event_ms = e->timestamp_ms;
    events_received++;
    last_event_ms = monotonic_ms();
    int p;
    for (p=0;p<publisher_count;p++) if(publishers[p].pid==e->worker_pid) break;
    if(p==publisher_count && p<64) { publishers[p].pid=e->worker_pid; publisher_count++; }
    if(p<publisher_count && e->dropped_events>publishers[p].drops) {
        publisher_drops += e->dropped_events-publishers[p].drops;
        publishers[p].drops=e->dropped_events;
    }
    if(e->type==EVENT_SYSTEM_STOPPING || e->type==EVENT_SYSTEM_FINISHED) {
        supervisor_seen=1;
        system_state=e->type==EVENT_SYSTEM_FINISHED?2:1;
        if(system_state==2) frozen_ms=monotonic_ms();
        snprintf(system_message,sizeof system_message,"%.95s",e->message);
        return;
    }
    if(e->type==EVENT_PROCESS_READY || e->type==EVENT_PROCESS_EXIT) {
        if(e->stage==NUM_STAGES) {
            if(strstr(e->message,"QC") || strstr(e->message,"Quality Control"))
                snprintf(qc_message,sizeof qc_message,"%.95s",e->message);
            else if(!system_state) { supervisor_seen=1; snprintf(system_message,sizeof system_message,"%.95s",e->message); }
        } else if(e->stage>=0 && e->stage<NUM_STAGES) {
            Worker *w=get_worker(e->worker_pid,e->stage);
            if(w && e->type==EVENT_PROCESS_EXIT) { w->exited=1; w->exit_status=e->exit_status; w->active=0; w->paused=0; }
        }
        return;
    }
    if(e->type==EVENT_CONTAINER_LOADED || e->type==EVENT_CONTAINER_UPDATED || e->type==EVENT_CONTAINER_EMPTY) {
        container_known=1; container_id=e->container_id;
        container_initial=e->container_initial_kg; container_remaining=e->container_remaining_kg;
        container_empty=e->type==EVENT_CONTAINER_EMPTY;
        if(e->type==EVENT_CONTAINER_LOADED && belt_state<0) belt_state=1;
        return;
    }
    if(e->stage<0 || e->stage>=NUM_STAGES) return;
    if(e->type==EVENT_QC_ALARM) {
        char msg[96];
        const char *kind=e->alarm_type==ALARM_TEMPERATURE?"Temperature (C)":e->alarm_type==ALARM_PRESSURE?"Pressure (bar)":e->alarm_type==ALARM_TIMEOUT?"Processing time (ms)":"Stage down / other";
        snprintf(msg,sizeof msg,"%s: %.2f",kind,e->alarm_value);
        add_alert(e,msg); return;
    }

    if (e->type == EVENT_BELT_STOP) {
        belt_state = 0;
        return;
    }

    if (e->type == EVENT_BELT_RESUME) {
        belt_state = 1;
        return;
    }

    if (e->batch_id < 0) {
        if(e->type==EVENT_STAGE_PAUSE || e->type==EVENT_STAGE_RESUME) {
            Worker *idle=get_worker(e->worker_pid,e->stage);
            if(idle) idle->paused=e->type==EVENT_STAGE_PAUSE;
        }
        return;
    }

    Worker *w = get_worker(e->worker_pid, e->stage);
    TimingRecord *r = get_record(e);

    if (!w || !r)
        return;

    switch (e->type) {

    case EVENT_BATCH_SENT: r->sent=1; break;
    case EVENT_BATCH_RECEIVED: r->received=1; break;
    case EVENT_STAGE_START:

        if (w->active && w->batch != e->batch_id)
            incomplete_events++;

        w->active = 1;
        w->paused = 0;
        w->batch = e->batch_id;

        r->start = e->timestamp_ms;
        r->has_start = 1;

        break;

    case EVENT_STAGE_END:

        if (r->has_end)
            break;

        r->end = e->timestamp_ms;
        r->has_end = 1;
        r->reading = *e;

        w->active = 0;
        w->paused = 0;
        w->batch = -1;

        monitors[e->stage].completed++;

        update_readings(e);

        if (r->has_start && r->end >= r->start) {
            monitors[e->stage].total_observed_ms +=
                r->end - r->start;

            monitors[e->stage].timed_records++;
        } else {
            incomplete_events++;
        }

        if (e->stage == STAGE_PRESSING) {
            observed_completions++;

            initial_total += e->initial_kg;
            oil_total += e->oil_kg;
            oil_history[observed_completions-1]=oil_total;
            oil_times[observed_completions-1]=e->timestamp_ms;
            debris_total += e->debris_kg;
            vegetable_water_total += e->veg_water_kg;
            pomace_total += e->pomace_kg;
            wash_water_total += e->water_used_l;
        }

        break;

    case EVENT_STAGE_PAUSE:

        w->paused = 1;
        w->batch = e->batch_id;
        r->pause_start = e->timestamp_ms;

        break;

    case EVENT_STAGE_RESUME:

        w->paused = 0;

        if (r->pause_start > 0) {
            r->paused_ms +=
                e->timestamp_ms - r->pause_start;

            r->pause_start = 0;
        }

        break;

    case EVENT_BATCH_DROPPED:

        r->dropped = 1;
        r->end = e->timestamp_ms;

        w->active = 0;
        w->paused = 0;
        w->batch = -1;

        break;

    default:
        break;
    }
}

/* Non-blocking IPC */

static void read_telemetry(void)
{
    TelemetryEvent event;

    for (int i = 0; i < 256; i++) {

        ssize_t n = read(
            telemetry_fd, &event, sizeof event
        );

        if (n == sizeof event) {
            handle_event(&event);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            if (n > 0)
                incomplete_events++;

            break;
        }
    }
}

static void read_status(void)
{
    GuiStatus incoming;

    for (int i = 0; i < 256; i++) {

        ssize_t n = read(
            gui_fd, &incoming, sizeof incoming
        );

        if (n == sizeof incoming) {
            status = incoming;
            have_status = 1;
            last_status_ms=monotonic_ms();
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

static int active_workers(StageId stage)
{
    int count = 0;

    for (int i = 0; i < worker_count; i++)
        if (workers[i].stage == stage &&
            workers[i].active &&
            !workers[i].paused)
            count++;

    return count;
}

static int paused_workers(StageId stage)
{
    int count = 0;

    for (int i = 0; i < worker_count; i++)
        if (workers[i].stage == stage &&
            workers[i].paused)
            count++;

    return count;
}

/* Dashboard header */

static void request_stop(void);

static void draw_header(void)
{
    rect(0, 0, WIDTH, 122, IVORY);

    draw_logo(18, 8, 108);

    text(145, 40, OLIVE,
         GLUT_BITMAP_TIMES_ROMAN_24,
         "ASOURA");

    text(145, 65, DARK,
         GLUT_BITMAP_HELVETICA_18,
         "Intelligent Olive Press Simulation");

    text(145, 89, LEAF,
         GLUT_BITMAP_HELVETICA_12,
         "From Olive to Liquid Gold.");

    rect(760, 20, 270, 36, system_state || stop_sent ? GRAY : RED);
    text(775, 43, WHITE, GLUT_BITMAP_HELVETICA_18, "%s",
         system_state==2 ? "Simulation finished" : system_state==1 || stop_sent ? "Stopping simulation" : "Stop Simulation");
    text(760, 78, DARK, GLUT_BITMAP_HELVETICA_12, "%s",
         system_state==2 ? "Final observed results - X to close" : supervisor_seen ? "Supervisor connected" : "Awaiting supervisor event");
    circle(1060, 35, 6,
           first_event_ms >= 0 ? LEAF : GRAY);

    text(1075, 40, DARK,
         GLUT_BITMAP_HELVETICA_12,
         "%s",
         first_event_ms >= 0 ?
         "TELEMETRY RECEIVED" : "WAITING FOR DATA");

    if (first_event_ms >= 0)
        text(1075, 65, OLIVE,
             GLUT_BITMAP_HELVETICA_18,
             "%.1f s",
             (view_now() - first_event_ms) / 1000.0);

    rect(0, 122, WIDTH, 48, OLIVE);

    for (int i = 0; i < 7; i++) {
        float x = i * (WIDTH / 7.0f);

        if (selected_tab == i)
            rect(x, 122, WIDTH/7.0f, 48, LEAF);

        text(x + 12, 151, WHITE,
             GLUT_BITMAP_HELVETICA_18,
             "%d  %s", i + 1, tabs[i]);

        if (selected_tab == i)
            rect(x, 166, WIDTH/7.0f, 4, GOLD);
    }
}

/* Production line illustrations */


static const Color STEEL = {0.64f,0.69f,0.66f};
static const Color SHADE = {0.31f,0.38f,0.34f};
static const Color WATER = {0.24f,0.65f,0.76f};

static void quad(float x,float y,float a,float b,float c,float d,
                 float e,float f,Color col)
{
    color(col);
    glBegin(GL_QUADS);
    glVertex2f(x,y); glVertex2f(a,b);
    glVertex2f(c,d); glVertex2f(e,f);
    glEnd();
}

static void solid(float x,float y,float w,float h,float depth,Color front)
{
    rect(x,y,w,h,front);
    quad(x,y,x+depth,y-depth*.55f,x+w+depth,y-depth*.55f,x+w,y,STEEL);
    quad(x+w,y,x+w+depth,y-depth*.55f,x+w+depth,y+h-depth*.55f,x+w,y+h,SHADE);
}

static void rotor(float x,float y,float r,float phase)
{
    circle(x,y,r,DARK);
    circle(x,y,r-3,STEEL);
    for(int k=0;k<6;k++){
        float a=phase+k*1.04719755f;
        quad(x,y,x+cosf(a)*r*.8f,y+sinf(a)*r*.8f,
             x+cosf(a+.35f)*r*.8f,y+sinf(a+.35f)*r*.8f,
             x+cosf(a+.8f)*5,y+sinf(a+.8f)*5,OLIVE);
    }
    circle(x,y,4,GOLD);
}

static void draw_machine(int stage,float x,float y,int active)
{
    float phase=active?(float)fmod(view_now()/180.0,6.2831853):0;
    Color body=active?LEAF:STEEL;
    quad(x-8,y+116,x+124,y+116,x+145,y+104,x+13,y+104,LIGHT);
    solid(x+4,y+94,116,12,13,SHADE);
    solid(x+15,y+70,8,24,5,SHADE);
    solid(x+101,y+70,8,24,5,SHADE);
    switch(stage){
    case STAGE_RECEPTION:
        quad(x+5,y+12,x+115,y+12,x+93,y+62,x+30,y+62,body);
        quad(x+5,y+12,x+18,y+3,x+128,y+3,x+115,y+12,STEEL);
        int olives=container_known && container_initial>0 ? (int)ceilf(15*fmaxf(0,fminf(1,container_remaining/container_initial))) : 0;
        for(int i=0;i<olives;i++)
            circle(x+24+(i%5)*18,y+20+(i/5)*10,5,i%3?OLIVE:LEAF);
        solid(x+48,y+62,28,24,8,SHADE);
        break;
    case STAGE_CLEANING:
        solid(x+10,y+18,100,65,12,body);
        rotor(x+60,y+50,27,phase);
        if(active) for(int i=0;i<4;i++){
            float dx=fmodf(phase*20+i*21,90);
            line(x+16+dx,y+85,x+26+dx,y+80,GOLD);
        }
        break;
    case STAGE_WASHING:
        solid(x+8,y+44,105,39,12,body);
        rect(x+15,y+51,90,22,WATER);
        solid(x+15,y+10,90,8,8,SHADE);
        for(int i=0;i<5;i++){
            rect(x+22+i*18,y+18,5,9,STEEL);
            if(active) for(int j=0;j<3;j++)
                circle(x+24+i*18,y+28+fmodf(phase*8+j*9,24),2,WATER);
        }
        break;
    case STAGE_CRUSHING:
        solid(x+8,y+18,105,65,12,body);
        rotor(x+38,y+50,23,phase);
        rotor(x+83,y+50,23,-phase);
        break;
    case STAGE_MALAXATION:
        solid(x+7,y+25,108,57,12,body);
        rect(x+14,y+34,94,38,DARK);
        if(active) rect(x+17,y+53,88,16,OIL);   // empty when the stage is not working
        for(int i=0;i<4;i++)
            rotor(x+28+i*22,y+49,12,phase);
        break;
    case STAGE_PRESSING: {
        solid(x+12,y+8,100,12,12,body);
        solid(x+16,y+20,10,64,6,SHADE);
        solid(x+96,y+20,10,64,6,SHADE);
        float shift=active?8*(1+cosf(phase)):0;
        solid(x+55,y+20,14,19+shift,5,STEEL);
        solid(x+31,y+39+shift,60,9,6,active?OIL:SHADE);   // paste only while pressing
        solid(x+31,y+67,60,12,6,body);
        if(active) for(int i=0;i<3;i++)
            circle(x+62,y+80+fmodf(phase*8+i*7,16),3,OIL);
        break;
    }
    default: break;
    }
}

static void metric(float x, float y,
                   float w, const char *label,
                   const char *value)
{
    panel(x, y, w, 90);

    text(x + 15, y + 25, GRAY,
         GLUT_BITMAP_HELVETICA_12,
         "%s", label);

    text(x + 15, y + 61, OLIVE,
         GLUT_BITMAP_TIMES_ROMAN_24,
         "%s", value);

    rect(x, y, 4, 90, GOLD);
}


static void draw_factory(void)
{
    char value[64];
    heading(30,205,"Live olive press");
    text(30,228,DARK,GLUT_BITMAP_HELVETICA_12,"Select any machine for sensor readings and batch details.");
    panel(25,245,1230,310);
    rect(40,260,1200,275,IVORY);
    /* Perspective floor and machine foundations. */
    quad(42,425,1175,425,1238,505,105,505,LIGHT);
    for(int i=0;i<12;i++) line(45+i*100,425,108+i*100,505,WHITE);
    for(int i=0;i<4;i++) line(65,445+i*18,1210,445+i*18,WHITE);
    for(int st=0;st<NUM_STAGES;st++){
        float x=49+st*199;
        int active=active_workers(st), paused=paused_workers(st), exited=0;
        for(int k=0;k<worker_count;k++) if(workers[k].stage==(StageId)st && workers[k].exited) exited++;
        StageMonitor *m=&monitors[st];
        Color c=m->abnormal?RED:paused?GOLD:active?LEAF:GRAY;
        int running=active>0 && !system_state;
        rect(x,274,184,39,WHITE); rect(x,274,4,39,c);
        text(x+12,299,DARK,GLUT_BITMAP_HELVETICA_18,"%s",stage_names[st]);
        circle(x+171,293,5,c);
        glPushMatrix(); glTranslatef(x+5,320,0); glScalef(1.20f,1.20f,1);
        draw_machine(st,0,0,running); glPopMatrix();
        if(st==STAGE_RECEPTION){
            solid(x+10,451,150,12,6,SHADE);
            float shift=belt_state==1 && !system_state?(float)fmod(view_now()/55,20):0;
            for(int j=0;j<7;j++){
                circle(x+17+j*20+shift,457,4,STEEL);
                if(running && container_remaining>0) circle(x+17+j*20+shift,445,4,OLIVE);
            }
        }
        if(st<NUM_STAGES-1){
            line(x+165,411,x+198,411,SHADE); line(x+191,406,x+198,411,SHADE); line(x+191,416,x+198,411,SHADE);
            /* A moving marker represents a recently observed transfer, not a physical position. */
            double latest=-1;
            for(int k=record_count-1;k>=0;k--) if(records[k].stage==(StageId)st && records[k].sent && records[k].has_end){latest=records[k].end;break;}
            double age=view_now()-latest;
            if(!system_state && latest>=0 && age>=0 && age<700) circle(x+165+(float)(age/700)*30,411,4,GOLD);
        }
        const char *label=system_state==2?"Ended":paused?"Paused":active?"Processing":exited>=cfg.workers[st]?"Exited":"Waiting";
        text(x+5,488,c,GLUT_BITMAP_HELVETICA_18,"%s",label);
        text(x+5,509,DARK,GLUT_BITMAP_HELVETICA_12,"Batches: %d | Workers: %d/%d",m->completed,active,cfg.workers[st]);
        if(m->abnormal) rect(x,518,180,4,RED);
    }
    panel(25,570,390,180); heading(42,596,"Olive supply");
    if(container_known && container_initial>0){
        float f=fmaxf(0,fminf(1,container_remaining/container_initial));
        rect(48,612,95,112,LIGHT); rect(48,724-112*f,95,112*f,LEAF);
        text(160,641,DARK,GLUT_BITMAP_HELVETICA_18,"%.1f kg left",container_remaining);
        text(160,668,DARK,GLUT_BITMAP_HELVETICA_12,"Container %d / %d",container_id+1,cfg.num_containers);
        text(160,695,DARK,GLUT_BITMAP_HELVETICA_12,"Belt: %s",belt_state==1?"Running":belt_state==0?"Stopped":"Unknown");
    }else text(42,650,DARK,GLUT_BITMAP_HELVETICA_18,"Waiting for olives");
    panel(430,570,400,180); heading(448,596,"Olive oil");
    /* Tank fill is relative to the configured maximum possible oil yield. */
    double capacity=(double)cfg.num_containers*cfg.container_kg.max*cfg.oil_pct.max/100.0;
    double produced=have_status?status.total_oil_kg:oil_total;
    float fill=(float)fmax(0,fmin(1,produced/fmax(1,capacity)));
    solid(452,614,95,110,9,STEEL); rect(460,622,79,94,IVORY); rect(460,716-94*fill,79,94*fill,OIL);
    if(have_status || observed_completions) snprintf(value,sizeof value,"%.2f kg",produced);else strcpy(value,"--");
    text(570,650,OLIVE,GLUT_BITMAP_TIMES_ROMAN_24,"%s",value);
    text(570,677,DARK,GLUT_BITMAP_HELVETICA_12,"Oil produced");
    text(570,704,DARK,GLUT_BITMAP_HELVETICA_12,"Tank scale: %.0f kg",capacity);
    panel(845,570,410,180); heading(863,596,"Production status");
    if(have_status){
        text(863,636,OLIVE,GLUT_BITMAP_TIMES_ROMAN_24,"%d batches completed",status.batches_done);
        text(863,670,DARK,GLUT_BITMAP_HELVETICA_18,"%.1f batches/min",status.throughput_per_min);
        circle(870,706,6,status.alarms?RED:LEAF);
        text(885,712,DARK,GLUT_BITMAP_HELVETICA_18,"QC alarms: %d / %d",status.alarms,cfg.max_alarms);
    }else text(863,650,DARK,GLUT_BITMAP_HELVETICA_18,"Waiting for QC");
}

/* Actual event timing diagram */

static void draw_pipeline(void)
{
    heading(30, 205, "Real-time pipeline timing");

    text(30, 230, GRAY,
         GLUT_BITMAP_HELVETICA_12,
         system_state==2?"Full observed session | Gold edge: pause | Left/Right: batch | A: all":"Last 30 seconds | Gold edge: pause | Left/Right: batch | A: all");
    if(selected_batch >= 0) text(950,205,GOLD,GLUT_BITMAP_HELVETICA_18,"Batch %d",selected_batch);
    else text(950,205,GRAY,GLUT_BITMAP_HELVETICA_12,"All batches");

    panel(30, 250, 1220, 350);

    double now = view_now();
    double start = system_state==2 && first_event_ms>=0 ? first_event_ms : now - 30000.0;

    if (first_event_ms >= 0 &&
        start < first_event_ms)
        start = first_event_ms;

    double span = now - start;

    if (span < 1000.0)
        span = 1000.0;

    const float left = 180;
    const float plot_width = 1030;

    for (int s = 0; s < NUM_STAGES; s++) {

        float y = 280 + s * 49.0f;

        text(45, y + 18, DARK,
             GLUT_BITMAP_HELVETICA_12,
             "%s", stage_names[s]);

        rect(left, y, plot_width, 34, IVORY);
    }

    for (int i = 0; i < record_count; i++) {

        TimingRecord *r = &records[i];

        if (!r->has_start || (selected_batch >= 0 && r->batch != selected_batch))
            continue;

        double end = (r->has_end || r->dropped) ?
                     r->end : now;

        if (end < start || r->start > now)
            continue;

        double begin = fmax(r->start, start);
        end = fmin(end, now);

        if (end < begin)
            continue;

        float x = left +
                  (float)((begin - start) / span) * plot_width;

        float w =
            (float)((end - begin) / span) * plot_width;

        float y = 280 + r->stage * 49.0f;

        int lane = 0;

        for (int k = 0; k < worker_count; k++) {
            if (workers[k].stage != r->stage)
                continue;

            if (workers[k].pid == r->pid)
                break;

            lane++;
        }

        int lanes = cfg.workers[r->stage];

        if (lanes < 1)
            lanes = 1;

        float lane_height = 34.0f / lanes;

        if (lane >= lanes)
            lane = lanes - 1;

        y += lane * lane_height;

        Color c = r->dropped ? RED :
                  r->has_end ? LEAF : GOLD;

        rect(x, y, fmaxf(w, 1.0f),
             fmaxf(lane_height - 1, 1), c);

        if(r->paused_ms>0 || r->pause_start>0) rect(x,y,fmaxf(w,1),3,GOLD);
        if (w > 35 && lane_height >= 12)
            text(x + 3, y + 11, WHITE,
                 GLUT_BITMAP_HELVETICA_10,
                 "B%d", r->batch);
    }

    for (int i = 0; i <= 5; i++) {
        float x = left + i * plot_width / 5.0f;

        line(x, 270, x, 560, GRAY);

        text(x - 12, 580, DARK,
             GLUT_BITMAP_HELVETICA_10,
             "%.1fs",
             -(span / 1000.0) * (5 - i) / 5.0);
    }

    rect(35, 620, 15, 12, LEAF);
    text(58, 631, DARK,
         GLUT_BITMAP_HELVETICA_12, "Completed");

    rect(180, 620, 15, 12, GOLD);
    text(203, 631, DARK,
         GLUT_BITMAP_HELVETICA_12, "Open interval");

    rect(340, 620, 15, 12, RED);
    text(363, 631, DARK,
         GLUT_BITMAP_HELVETICA_12, "Dropped");

    int candidate = -1;
    double highest = -1.0;

    for (int s = 0; s < NUM_STAGES; s++) {

        StageMonitor *m = &monitors[s];

        if (!m->timed_records || cfg.workers[s] < 1)
            continue;

        double estimate =
            m->total_observed_ms /
            m->timed_records /
            cfg.workers[s];

        if (estimate > highest) {
            highest = estimate;
            candidate = s;
        }
    }

    panel(30, 650, 1220, 95);

    heading(48, 680, "Estimated bottleneck");

    if (candidate >= 0) {
        text(48, 708, OLIVE,
             GLUT_BITMAP_HELVETICA_18,
             "%s | %.0f ms estimated service interval",
             stage_names[candidate], highest);
    } else {
        text(48, 708, GRAY,
             GLUT_BITMAP_HELVETICA_12,
             "Waiting for complete timing intervals");
    }

    text(48, 730, GRAY,
         GLUT_BITMAP_HELVETICA_12,
         "Estimate uses observed mean stage duration / worker count.");
}


/* Visual indicators use only received measurements. */
static void progress(float x,float y,float w,float h,double fraction,Color c)
{
    rect(x,y,w,h,LIGHT);
    rect(x,y,w*(float)fmax(0,fmin(1,fraction)),h,c);
}
static void gauge(float x,float y,float value,float lo,float hi,int valid,const char *label,const char *unit,int time_only)
{
    float span=fmaxf(hi-lo,1.0f), low=lo-span*.25f, high=hi+span*.25f;
    int good=valid && isfinite(value) && value>=(time_only?0:lo) && value<=hi;
    if(time_only) low=0;
    float ratio=valid && isfinite(value)?fmaxf(0,fminf(1,(value-low)/(high-low))):0;
    for(int i=0;i<40;i++) {
        float a=3.14159265f-i*3.14159265f/40, b=3.14159265f-(i+1)*3.14159265f/40;
        quad(x+43*cosf(a),y-43*sinf(a),x+43*cosf(b),y-43*sinf(b),x+34*cosf(b),y-34*sinf(b),x+34*cosf(a),y-34*sinf(a),valid && i<ratio*40?(good?LEAF:RED):LIGHT);
    }
    if(valid && isfinite(value)) text(x-25,y-7,DARK,GLUT_BITMAP_HELVETICA_18,"%.1f",value);
    else text(x-9,y-7,GRAY,GLUT_BITMAP_HELVETICA_18,"--");
    text(x-30,y+12,DARK,GLUT_BITMAP_HELVETICA_12,"%s",unit);
    text(x-44,y+29,DARK,GLUT_BITMAP_HELVETICA_12,"%s",label);
    text(x-44,y+45,DARK,GLUT_BITMAP_HELVETICA_10,"%.0f - %.0f",time_only?0:lo,hi);
}
static float reading_value(const TimingRecord *r,int kind)
{
    return kind==0?r->reading.temperature_c:kind==1?r->reading.pressure_bar:r->reading.reported_time_ms;
}
static void history(float x,float y,float w,float h,int stage,int kind,float lo,float hi)
{
    int ids[24], n=0;
    for(int i=record_count-1;i>=0 && n<24;i--)
        if(records[i].stage==(StageId)stage && records[i].has_end && isfinite(reading_value(&records[i],kind))) ids[n++]=i;
    float low=lo, high=hi;
    for(int i=0;i<n;i++){float v=reading_value(&records[ids[i]],kind);low=fminf(low,v);high=fmaxf(high,v);}
    float span=fmaxf(high-low,0.1f);low-=span*.1f;high+=span*.1f;span=high-low;
    rect(x,y,w,h,IVORY);
    rect(x,y+(high-hi)/span*h,w,(hi-lo)/span*h,LIGHT);
    for(int i=0;i<n;i++){
        float v=reading_value(&records[ids[n-1-i]],kind), px=x+i*w/fmaxf(n-1,1), py=y+(high-v)/span*h;
        if(i){float prev=reading_value(&records[ids[n-i]],kind);line(x+(i-1)*w/fmaxf(n-1,1),y+(high-prev)/span*h,px,py,OLIVE);}
        circle(px,py,2.5f,v<lo || v>hi?RED:LEAF);
    }
    if(!n) text(x+8,y+h/2,DARK,GLUT_BITMAP_HELVETICA_12,"Awaiting samples");
}

/* Quality monitoring */

static void draw_quality(void)
{
    heading(30,205,"Quality control | Live sensor dashboard");
    text(760,205,DARK,GLUT_BITMAP_HELVETICA_12,"Latest stage readings / last 24 observed samples");
    for(int st=0;st<NUM_STAGES;st++){
        float x=30+(st%3)*415,y=225+(st/3)*265;
        StageMonitor *m=&monitors[st];
        Color c=!m->available?GRAY:m->abnormal?RED:LEAF;
        panel(x,y,395,250);rect(x,y,395,5,c);
        heading(x+15,y+27,stage_names[st]);
        circle(x+245,y+22,5,c);
        text(x+257,y+27,c,GLUT_BITMAP_HELVETICA_12,"%s",!m->available?"AWAITING":m->abnormal?"OUT OF RANGE":"NORMAL");
        gauge(x+70,y+91,m->temperature,cfg.temp_c[st].min,cfg.temp_c[st].max,m->available,"Temperature","C",0);
        gauge(x+198,y+91,m->pressure,cfg.pressure_bar[st].min,cfg.pressure_bar[st].max,m->available,"Pressure","bar",0);
        gauge(x+326,y+91,m->reported_ms,0,cfg.stage_time_ms[st].max,m->available,"Process time","ms",1);
        text(x+15,y+157,DARK,GLUT_BITMAP_HELVETICA_12,"Temperature trend");
        text(x+205,y+157,DARK,GLUT_BITMAP_HELVETICA_12,"Pressure trend");
        history(x+15,y+166,175,53,st,0,cfg.temp_c[st].min,cfg.temp_c[st].max);
        history(x+205,y+166,175,53,st,1,cfg.pressure_bar[st].min,cfg.pressure_bar[st].max);
        if(m->available) text(x+15,y+239,DARK,GLUT_BITMAP_HELVETICA_12,"Latest B%d | %d observed readings",m->batch,m->completed);
        else text(x+15,y+239,DARK,GLUT_BITMAP_HELVETICA_12,"Sensor history starts at first stage end");
    }
}

static int reading_normal(const TimingRecord *r)
{
    int st=r->stage; const TelemetryEvent *e=&r->reading;
    return isfinite(e->temperature_c) && isfinite(e->pressure_bar) &&
        e->temperature_c>=cfg.temp_c[st].min && e->temperature_c<=cfg.temp_c[st].max &&
        e->pressure_bar>=cfg.pressure_bar[st].min && e->pressure_bar<=cfg.pressure_bar[st].max &&
        e->reported_time_ms>=0 && e->reported_time_ms<=cfg.stage_time_ms[st].max;
}
static void draw_inspector(void)
{
    int st=selected_stage; StageMonitor *m=&monitors[st]; char v[64];
    heading(30,205,stage_names[st]);
    rect(1000,185,250,40,OLIVE); text(1020,211,WHITE,GLUT_BITMAP_HELVETICA_18,"Back to factory");
    panel(30,230,300,290); draw_machine(st,105,260,active_workers(st)>0 && system_state!=2);
    text(50,405,DARK,GLUT_BITMAP_HELVETICA_18,"%s",system_state==2?"Session ended":paused_workers(st)?"Paused":active_workers(st)?"Processing":"Waiting / idle");
    text(50,435,DARK,GLUT_BITMAP_HELVETICA_18,"Workers: %d / %d",active_workers(st),cfg.workers[st]);
    text(50,465,DARK,GLUT_BITMAP_HELVETICA_18,"Completed: %d",m->completed);
    progress(50,480,250,12,(double)active_workers(st)/fmax(1,cfg.workers[st]),LEAF);
    panel(345,230,905,290); heading(365,260,"Latest completed operation / sensor limits");
    gauge(475,335,m->temperature,cfg.temp_c[st].min,cfg.temp_c[st].max,m->available,"Temperature","C",0);
    gauge(765,335,m->pressure,cfg.pressure_bar[st].min,cfg.pressure_bar[st].max,m->available,"Pressure","bar",0);
    gauge(1055,335,m->reported_ms,0,cfg.stage_time_ms[st].max,m->available,"Process time","ms",1);
    text(365,405,DARK,GLUT_BITMAP_HELVETICA_12,"Temperature history"); history(365,415,410,75,st,0,cfg.temp_c[st].min,cfg.temp_c[st].max);
    text(800,405,DARK,GLUT_BITMAP_HELVETICA_12,"Pressure history"); history(800,415,425,75,st,1,cfg.pressure_bar[st].min,cfg.pressure_bar[st].max);
    panel(30,535,600,215); heading(50,565,"Worker activity");
    int n=0; for(int i=0;i<worker_count && n<6;i++) if(workers[i].stage==(StageId)st){Worker *w=&workers[i];float y=580+n++*25; circle(60,y+8,5,w->exited?GRAY:w->paused?GOLD:w->active?LEAF:GRAY);text(75,y+13,DARK,GLUT_BITMAP_HELVETICA_12,"PID %ld | %s",(long)w->pid,w->exited?"Exited":w->paused?"Paused":w->active?"Processing":"Idle");if(w->batch>=0 && w->active)text(420,y+13,DARK,GLUT_BITMAP_HELVETICA_12,"Batch B%d",w->batch);}
    panel(645,535,605,215);heading(665,565,"Stage-specific production data");
    TimingRecord *last=NULL;int normal=0,total=0;for(int i=0;i<record_count;i++)if(records[i].stage==(StageId)st && records[i].has_end){total++;normal+=reading_normal(&records[i]);if(!last || records[i].end>last->end)last=&records[i];}
    if(last){TelemetryEvent *e=&last->reading; text(665,595,DARK,GLUT_BITMAP_HELVETICA_18,"Batch B%d | %.2f kg input",e->batch_id,e->initial_kg);
    if(st==STAGE_CLEANING)snprintf(v,sizeof v,"Debris removed: %.2f kg",e->debris_kg);else if(st==STAGE_WASHING)snprintf(v,sizeof v,"Wash water: %.2f L",e->water_used_l);else if(st==STAGE_PRESSING)snprintf(v,sizeof v,"Oil extracted: %.2f kg",e->oil_kg);else snprintf(v,sizeof v,"Remaining material: %.2f kg",e->weight_kg);
    text(665,625,OLIVE,GLUT_BITMAP_HELVETICA_18,"%s",v);text(665,655,DARK,GLUT_BITMAP_HELVETICA_12,"Within limits: %d / %d observed readings",normal,total);progress(665,670,550,16,(double)normal/total,LEAF);}
    else text(665,610,DARK,GLUT_BITMAP_HELVETICA_18,"First completed reading pending");
}

/* Production analytics */

static void draw_analytics(void)
{
    char v[64];heading(30,205,"Production analytics | Material and throughput");
    if(have_status) snprintf(v,sizeof v,"%.2f kg",status.total_oil_kg);else strcpy(v,"--");metric(30,225,390,"QC OIL PRODUCTION",v);
    if(have_status) snprintf(v,sizeof v,"%.1f / min",status.throughput_per_min);else strcpy(v,"--");metric(445,225,390,"QC THROUGHPUT",v);
    if(initial_total>0) snprintf(v,sizeof v,"%.2f%%",100*oil_total/initial_total);else strcpy(v,"--");metric(860,225,390,"OBSERVED OIL YIELD",v);
    panel(30,330,595,215);heading(45,355,per_batch_chart?"Oil per completed batch":"Cumulative oil production");
    rect(465,337,145,25,LIGHT);text(475,354,DARK,GLUT_BITMAP_HELVETICA_12,per_batch_chart?"Cumulative view":"Per-batch view");
    if(per_batch_chart){float maxoil=1;int n=0;for(int i=0;i<record_count;i++)if(records[i].stage==STAGE_PRESSING && records[i].has_end){n++;maxoil=fmaxf(maxoil,records[i].reading.oil_kg);}rect(85,375,515,140,IVORY);for(int k=0;k<=4;k++){float yy=515-k*32.5f;line(85,yy,600,yy,LIGHT);text(48,yy+4,DARK,GLUT_BITMAP_HELVETICA_10,"%.1f",maxoil*k/4);}int j=0;float bw=515.0f/fmax(1,n);for(int i=0;i<record_count;i++)if(records[i].stage==STAGE_PRESSING && records[i].has_end){float h=130*records[i].reading.oil_kg/maxoil;rect(85+j++*bw,515-h,fmaxf(1,bw-1),h,OIL);}text(85,535,DARK,GLUT_BITMAP_HELVETICA_12,"kg per observed batch | %d batches",n);}else{
    rect(85,375,515,140,IVORY);
    for(int k=0;k<=4;k++){float yy=515-k*32.5f;line(85,yy,600,yy,LIGHT);text(48,yy+4,DARK,GLUT_BITMAP_HELVETICA_10,"%.0f",oil_total*k/4);}
    text(48,370,DARK,GLUT_BITMAP_HELVETICA_10,"kg");
    float px=85,py=515;double duration=fmax(1,view_now()-first_event_ms);
    for(int i=0;i<observed_completions;i++) {
        float nx=85+515*(float)fmax(0,fmin(1,(oil_times[i]-first_event_ms)/duration));
        nx=fmaxf(px,nx);
        float ny=515-130*(float)(oil_history[i]/fmax(0.001,oil_total));
        line(px,py,nx,py,GOLD);line(nx,py,nx,ny,GOLD);px=nx;py=ny;
    }
    line(px,py,600,py,GOLD);
    text(65,535,DARK,GLUT_BITMAP_HELVETICA_12,"Elapsed %.1f s | %.2f kg observed",first_event_ms>=0?duration/1000:0,oil_total);
    }
    panel(640,330,610,215);heading(655,355,"Pipeline stage completions");
    int max=1;for(int st=0;st<NUM_STAGES;st++)if(monitors[st].completed>max)max=monitors[st].completed;
    for(int st=0;st<NUM_STAGES;st++){float y=372+st*27;text(655,y+12,DARK,GLUT_BITMAP_HELVETICA_12,"%s",stage_names[st]);progress(790,y,390,14,(double)monitors[st].completed/max,st==STAGE_PRESSING?GOLD:LEAF);text(1190,y+12,DARK,GLUT_BITMAP_HELVETICA_12,"%d",monitors[st].completed);}
    panel(30,560,1220,195);heading(45,585,"Material balance | observed pressing ends");
    double vals[]={oil_total,vegetable_water_total,pomace_total,debris_total,initial_total-oil_total-vegetable_water_total-pomace_total-debris_total};
    Color cs[]={OIL,STEEL,OLIVE,LEAF,LIGHT};const char *names[]={"Oil","Vegetable water","Pomace","Debris","Residual / wash loss"};
    float x=45;for(int i=0;i<5;i++){float w=initial_total>0?1185*(float)fmax(0,vals[i]/initial_total):0;rect(x,600,w,35,cs[i]);x+=w;}
    for(int i=0;i<5;i++){float xx=45+i*235;circle(xx+5,660,5,cs[i]);text(xx+15,665,DARK,GLUT_BITMAP_HELVETICA_12,"%s",names[i]);text(xx+15,690,DARK,GLUT_BITMAP_HELVETICA_18,"%.2f kg",vals[i]);}
    text(45,730,DARK,GLUT_BITMAP_HELVETICA_12,"Input %.2f kg | External wash water %.2f L | OpenMP: separate measured benchmark",initial_total,wash_water_total);
}

/* Batch traceability, alarm history and runtime diagnostics. */
static int preferred_batch(void)
{
    int latest=-1, completed=-1;
    for(int i=0;i<record_count;i++) {
        TimingRecord *r=&records[i];
        if(r->batch>latest) latest=r->batch;
        if(r->stage==STAGE_PRESSING && r->has_end && !r->dropped && r->batch>completed) completed=r->batch;
    }
    return completed>=0?completed:latest;
}
static void draw_passport(void)
{
    int batch=selected_batch<0?preferred_batch():selected_batch;
    TimingRecord *rs[NUM_STAGES]={0};
    heading(30,205,"Batch passport | Trace a single batch");
    rect(900,185,150,40,LIGHT);rect(1060,185,150,40,LIGHT);
    text(920,210,OLIVE,GLUT_BITMAP_HELVETICA_18,"Previous");text(1090,210,OLIVE,GLUT_BITMAP_HELVETICA_18,"Next");
    if(batch<0){heading(30,280,"Waiting for first batch");return;}
    int done=0, container=-1; double start=-1, end=-1;
    for(int i=0;i<record_count;i++) if(records[i].batch==batch){
        TimingRecord *r=&records[i]; int st=r->stage;
        if(!rs[st] || r->has_end)rs[st]=r;
        if(r->container>=0)container=r->container;
        if(r->has_start && (start<0 || r->start<start))start=r->start;
        if(r->has_end && r->end>end)end=r->end;
    }
    for(int st=0;st<NUM_STAGES;st++)if(rs[st] && rs[st]->has_end)done++;
    panel(30,240,1220,90);text(50,277,OLIVE,GLUT_BITMAP_TIMES_ROMAN_24,"B%d",batch);
    if(container>=0)text(50,305,DARK,GLUT_BITMAP_HELVETICA_18,"Container %d",container+1);
    text(270,270,DARK,GLUT_BITMAP_HELVETICA_18,"%d / 6 stages completed",done);
    progress(270,285,650,20,done/6.0,LEAF);
    if(start>=0 && end>=start)text(960,290,OLIVE,GLUT_BITMAP_HELVETICA_18,"%.2f s observed",(end-start)/1000);
    panel(30,345,770,405);heading(50,375,"Processing checkpoints");
    text(320,375,GRAY,GLUT_BITMAP_HELVETICA_12,"Output mass");text(480,375,GRAY,GLUT_BITMAP_HELVETICA_12,"Duration / worker");
    line(68,407,68,702,LIGHT);
    for(int st=0;st<NUM_STAGES;st++){
        float y=390+st*56; TimingRecord *r=rs[st];
        Color c=!r?GRAY:r->dropped?RED:r->has_end?LEAF:GOLD;
        circle(68,y+22,13,c);text(64,y+27,WHITE,GLUT_BITMAP_HELVETICA_12,"%d",st+1);
        text(94,y+20,DARK,GLUT_BITMAP_HELVETICA_18,"%s",stage_names[st]);
        text(94,y+39,c,GLUT_BITMAP_HELVETICA_12,"%s",!r?"Not observed":r->dropped?"Dropped":r->has_end?"Completed":"In progress / transfer");
        if(r && r->has_end){
            if(st==STAGE_PRESSING)text(320,y+25,OIL,GLUT_BITMAP_HELVETICA_18,"%.2f kg oil",r->reading.oil_kg);
            else text(320,y+25,DARK,GLUT_BITMAP_HELVETICA_18,"%.2f kg",r->reading.weight_kg);
            text(480,y+20,DARK,GLUT_BITMAP_HELVETICA_18,"%d ms",r->reading.reported_time_ms);
            text(480,y+39,GRAY,GLUT_BITMAP_HELVETICA_12,"PID %ld",(long)r->pid);
            if(start>=0 && r->has_start)text(650,y+25,GRAY,GLUT_BITMAP_HELVETICA_12,"+%.1f s",(r->start-start)/1000);
        }
        line(90,y+51,780,y+51,LIGHT);
    }
    panel(815,345,435,405);heading(835,375,"Batch extraction");
    TimingRecord *p=rs[STAGE_PRESSING];
    if(p && p->has_end){
        TelemetryEvent *e=&p->reading; double f=e->initial_kg>0?e->oil_kg/e->initial_kg:0;
        text(835,420,OLIVE,GLUT_BITMAP_TIMES_ROMAN_24,"%.2f kg oil",e->oil_kg);
        text(835,452,DARK,GLUT_BITMAP_HELVETICA_18,"%.2f%% yield",100*f);
        progress(835,468,390,24,f,GOLD);
        text(835,520,DARK,GLUT_BITMAP_HELVETICA_18,"Original olives: %.2f kg",e->initial_kg);
        text(835,550,DARK,GLUT_BITMAP_HELVETICA_18,"Vegetable water: %.2f kg",e->veg_water_kg);
        text(835,580,DARK,GLUT_BITMAP_HELVETICA_18,"Pomace: %.2f kg",e->pomace_kg);
    }else text(835,420,GRAY,GLUT_BITMAP_HELVETICA_18,"Extraction pending");
    int n=0;for(int i=0;i<alert_count;i++)if(alerts[i].batch==batch)n++;
    line(835,620,1225,620,LIGHT);text(835,650,n?RED:LEAF,GLUT_BITMAP_HELVETICA_18,"%d retained alarm events",n);
    for(int i=alert_count-1;i>=0 && n>0;i--)if(alerts[i].batch==batch){text(835,680,RED,GLUT_BITMAP_HELVETICA_12,"%s",alerts[i].message);break;}
}
static void draw_alarms(void)
{
    heading(30,205,"Quality health | Alarm center");
    int n[NUM_STAGES]={0},ok[NUM_STAGES]={0},total=0,good=0;
    for(int i=0;i<record_count;i++)if(records[i].has_end){int st=records[i].stage;n[st]++;total++;if(reading_normal(&records[i])){ok[st]++;good++;}}
    panel(30,230,420,310);heading(50,260,"Normal observed readings");
    double f=total?(double)good/total:0;
    for(int i=0;i<100;i++){float a=i*6.2831853f/100,b=(i+1)*6.2831853f/100;quad(240+90*cosf(a),385+90*sinf(a),240+90*cosf(b),385+90*sinf(b),240+70*cosf(b),385+70*sinf(b),240+70*cosf(a),385+70*sinf(a),!total?LIGHT:i<100*f?LEAF:RED);}
    if(total)text(202,390,OLIVE,GLUT_BITMAP_TIMES_ROMAN_24,"%.1f%%",100*f);else text(225,390,GRAY,GLUT_BITMAP_HELVETICA_18,"--");
    text(165,415,DARK,GLUT_BITMAP_HELVETICA_18,"%d / %d",good,total);
    text(50,515,DARK,GLUT_BITMAP_HELVETICA_12,"Stage-end readings received by GUI");
    panel(465,230,785,310);heading(485,260,"Quality by stage");
    for(int st=0;st<NUM_STAGES;st++){float y=280+st*40;text(485,y+16,DARK,GLUT_BITMAP_HELVETICA_18,"%s",stage_names[st]);rect(650,y,450,20,LIGHT);if(n[st]){rect(650,y,450.0f*ok[st]/n[st],20,LEAF);rect(650+450.0f*ok[st]/n[st],y,450.0f*(n[st]-ok[st])/n[st],20,RED);}text(1120,y+16,DARK,GLUT_BITMAP_HELVETICA_12,"%d / %d",ok[st],n[st]);}
    panel(30,555,1220,195);heading(50,585,"QC alarm log");
    if(have_status)text(50,615,status.alarms?RED:LEAF,GLUT_BITMAP_HELVETICA_18,"%d / %d alarms",status.alarms,cfg.max_alarms);else text(50,615,GRAY,GLUT_BITMAP_HELVETICA_18,"Awaiting QC");
    progress(250,600,300,15,have_status?(double)status.alarms/fmax(1,cfg.max_alarms):0,RED);
    text(50,650,supervisor_seen && strstr(system_message,"all olives processed")?LEAF:GRAY,GLUT_BITMAP_HELVETICA_12,"%s",system_message);
    if(!alert_count)text(620,625,have_status && !status.alarms?LEAF:GRAY,GLUT_BITMAP_HELVETICA_18,"%s",have_status && !status.alarms?"No alarms reported":"No alarm events received");
    for(int i=0;i<5 && i<alert_count;i++){AlertRecord *a=&alerts[alert_count-1-i];float y=590+i*30;text(620,y,RED,GLUT_BITMAP_HELVETICA_12,"B%d | %s | %s",a->batch,stage_names[a->stage],a->message);}
}
static void draw_diagnostics(void)
{
    heading(30,205,"Live process network | Linux IPC");
    panel(30,230,1220,440);
    rect(420,245,440,55,OLIVE);text(440,268,WHITE,GLUT_BITMAP_HELVETICA_18,"Supervisor");text(440,288,WHITE,GLUT_BITMAP_HELVETICA_12,"%s",system_message);
    line(640,300,640,320,GOLD);line(130,320,1130,320,GOLD);
    for(int st=0;st<NUM_STAGES;st++){
        float x=45+st*200;int active=active_workers(st),paused=paused_workers(st);Color c=system_state==2?GRAY:paused?GOLD:active?LEAF:GRAY;
        line(x+85,320,x+85,345,GOLD);rect(x,345,170,125,IVORY);rect(x,345,170,5,c);
        heading(x+10,375,stage_names[st]);circle(x+150,370,6,c);
        text(x+10,399,DARK,GLUT_BITMAP_HELVETICA_12,"%s",system_state==2?"Ended":paused?"Paused":active?"Processing":"Waiting");
        text(x+10,422,DARK,GLUT_BITMAP_HELVETICA_12,"Workers %d / %d",active,cfg.workers[st]);
        text(x+10,449,OLIVE,GLUT_BITMAP_HELVETICA_18,"Batches %d",monitors[st].completed);
        line(x+85,470,x+85,500,LEAF);line(x+95,470,x+95,525,WATER);
        if(st<NUM_STAGES-1){line(x+170,405,x+200,405,OLIVE);line(x+194,400,x+200,405,OLIVE);line(x+194,410,x+200,405,OLIVE);}
        double latest=-1;for(int i=0;i<record_count;i++)if(records[i].stage==(StageId)st && records[i].has_end && records[i].end>latest)latest=records[i].end;
        double age=view_now()-latest;
        if(!system_state && latest>=0 && age>=0 && age<700){float f=(float)(age/700);circle(x+85,470+30*f,4,LEAF);circle(x+95,470+55*f,4,WATER);}
        if(st<NUM_STAGES-1 && !system_state){double sent=-1;for(int i=0;i<record_count;i++)if(records[i].stage==(StageId)st && records[i].sent && records[i].has_end && records[i].end>sent)sent=records[i].end;double a=view_now()-sent;if(sent>=0 && a>=0 && a<700)circle(x+170+30*(float)(a/700),405,5,GOLD);}
    }
    line(130,500,1130,500,LEAF);line(140,525,1140,525,WATER);line(335,500,335,565,LEAF);line(945,525,945,565,WATER);
    rect(180,565,310,65,OLIVE);text(195,590,WHITE,GLUT_BITMAP_HELVETICA_18,"Quality Control");text(195,612,WHITE,GLUT_BITMAP_HELVETICA_12,"%s",have_status?"QC snapshots received":"Awaiting QC");
    rect(790,565,310,65,OLIVE);text(805,590,WHITE,GLUT_BITMAP_HELVETICA_18,"OpenGL dashboard");text(805,612,WHITE,GLUT_BITMAP_HELVETICA_12,"Telemetry + QC snapshots");line(490,597,790,597,LEAF);text(560,588,DARK,GLUT_BITMAP_HELVETICA_12,"GUI FIFO");
    if(!system_state && have_status && monotonic_ms()-last_status_ms<700)circle(490+300*(float)fmax(0,fmin(1,(monotonic_ms()-last_status_ms)/700)),597,5,LEAF);
    text(50,652,GRAY,GLUT_BITMAP_HELVETICA_12,"Markers illustrate recent observed events; control links show configured connections.");
    panel(30,685,1220,65);text(50,710,OLIVE,GLUT_BITMAP_HELVETICA_18,"Events %lu",events_received);text(300,710,publisher_drops?GOLD:LEAF,GLUT_BITMAP_HELVETICA_18,"Reported drops %lu",publisher_drops);text(620,710,DARK,GLUT_BITMAP_HELVETICA_18,"Incomplete %d",incomplete_events);
    text(50,735,OLIVE,GLUT_BITMAP_HELVETICA_12,"Olive: batch pipes");text(300,735,LEAF,GLUT_BITMAP_HELVETICA_12,"Green: QC / GUI FIFO");text(620,735,WATER,GLUT_BITMAP_HELVETICA_12,"Blue: telemetry FIFO");text(930,735,GOLD,GLUT_BITMAP_HELVETICA_12,"Gold: control links");
}

/* Window rendering and interaction */

static void display(void)
{
    glClear(GL_COLOR_BUFFER_BIT);

    draw_header();

    switch(selected_tab) {
    case 0: if(inspector) draw_inspector(); else draw_factory(); break;
    case 1: draw_passport(); break;
    case 2: draw_pipeline(); break;
    case 3: draw_quality(); break;
    case 4: draw_alarms(); break;
    case 5: draw_analytics(); break;
    case 6: draw_diagnostics(); break;
    }

    rect(0, 770, WIDTH, 30, OLIVE);

    text(25, 789, WHITE,
         GLUT_BITMAP_HELVETICA_12,
         have_status?"ASOURA | QC snapshot received":"ASOURA | Waiting for QC snapshot");

    text(700, 789, WHITE,
         GLUT_BITMAP_HELVETICA_12,
         "%s | Keys 1-7 | ESC: close",
           system_state==2?"Final observed snapshot":stop_sent?"Stop requested":"Live monitoring");
    if(system_state!=2 && last_event_ms>0) text(410,789,WHITE,GLUT_BITMAP_HELVETICA_12,"Data age %.1fs",fmax(0,monotonic_ms()-last_event_ms)/1000);

    glutSwapBuffers();
}

static void reshape(int w, int h)
{
    if (w < 1)
        w = 1;

    if (h < 1)
        h = 1;

    window_width = w;
    window_height = h;

    glViewport(0, 0, w, h);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();

    glOrtho(0, WIDTH, HEIGHT, 0, -1, 1);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void request_stop(void)
{
    if (stop_requested || stop_sent || system_state || supervisor_pid <= 1)
        return;
    if (getppid() == supervisor_pid && kill(supervisor_pid, SIGINT) == 0)
        stop_sent = 1;
    else
        perror("GUI: stop request failed");
}

static void close_dashboard(void)
{
    stop_requested = 1;
}

static void keyboard(
    unsigned char key, int x, int y)
{
    (void)x;
    (void)y;

    if (key >= '1' && key <= '7') { selected_tab = key - '1'; inspector=0; }

    if (key == 'a' || key == 'A') selected_batch = -1;

    if (key == 27)
        close_dashboard();

    glutPostRedisplay();
}

static void special(int key,int x,int y)
{
    (void)x; (void)y;
    if(selected_tab != 1 && selected_tab != 2) return;
    int candidate=-1;
    int base=selected_batch<0?preferred_batch():selected_batch;
    for(int i=0;i<record_count;i++){
        int b=records[i].batch;
        if(key==GLUT_KEY_RIGHT && b>base &&
           (candidate<0 || b<candidate)) candidate=b;
        if(key==GLUT_KEY_LEFT && b<base &&
           b>candidate) candidate=b;
    }
    if(key==GLUT_KEY_LEFT || key==GLUT_KEY_RIGHT)
        if(candidate>=0) selected_batch=candidate;
    glutPostRedisplay();
}

static void mouse(
    int button, int state, int x, int y)
{
    if (button != GLUT_LEFT_BUTTON ||
        state != GLUT_DOWN)
        return;

    float px = x * (float)WIDTH / window_width;
    float py = y * (float)HEIGHT / window_height;

    if(px>=760 && px<=1030 && py>=20 && py<=56) { request_stop(); glutPostRedisplay(); return; }

    if(selected_tab==5 && px>=465 && px<=610 && py>=337 && py<=362){per_batch_chart=!per_batch_chart;glutPostRedisplay();return;}
    if(selected_tab==0 && inspector && py>=185 && py<=225 && px>=1000) { inspector=0; glutPostRedisplay(); return; }
    if(selected_tab==0 && !inspector && py>=274 && py<=535 && px>=49 && px<1243){
        int stage=(int)((px-49)/199);
        if(stage>=0 && stage<NUM_STAGES) { selected_stage=stage; inspector=1; }
    }
    if(selected_tab==1 && py>=185 && py<=225 && px>=900 && px<=1210) {
        if(selected_batch<0) selected_batch=preferred_batch();
        special(px<1055?GLUT_KEY_LEFT:GLUT_KEY_RIGHT,0,0);
    }
    if (py >= 122 && py < 170) {

        int tab = (int)(px / (WIDTH / 7.0f));

        if (tab >= 0 && tab < 7) { selected_tab = tab; inspector=0; }
    }

    glutPostRedisplay();
}

static void timer(int value)
{
    (void)value;

    read_telemetry();
    read_status();

    if (stop_requested) {
        if(frozen_ms<=0) frozen_ms=monotonic_ms();
        read_telemetry();
        read_status();
        glutLeaveMainLoop();
        return;
    }

    glutPostRedisplay();
    glutTimerFunc(system_state==2 ? 200 : 33, timer, 0);
}

/* Entry point */

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr,
                "Usage: %s <config_file>\n",
                argv[0]);

        return EXIT_FAILURE;
    }

    if (load_config(argv[1], &cfg) != 0) {
        fprintf(stderr, "GUI: invalid configuration\n");
        return EXIT_FAILURE;
    }

    struct sigaction sa;

    memset(&sa, 0, sizeof sa);

    sa.sa_handler = on_shutdown;
    sigemptyset(&sa.sa_mask);

    if (sigaction(SIG_SHUTDOWN, &sa, NULL) != 0) {
        perror("GUI sigaction");
        return EXIT_FAILURE;
    }

    supervisor_pid = getppid();
    signal(SIGINT, SIG_IGN);

    telemetry_fd = open(
        FIFO_TELEMETRY, O_RDWR | O_NONBLOCK
    );

    gui_fd = open(
        FIFO_GUI, O_RDWR | O_NONBLOCK
    );

    if (telemetry_fd < 0 || gui_fd < 0) {

        perror("GUI FIFO");

        if (telemetry_fd >= 0)
            close(telemetry_fd);

        if (gui_fd >= 0)
            close(gui_fd);

        return EXIT_FAILURE;
    }

    int glut_argc = 1;
    char *glut_argv[] = {argv[0], NULL};

    glutInit(&glut_argc, glut_argv);

    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA);
    glutInitWindowSize(WIDTH, HEIGHT);

    glutCreateWindow(
        "Asoura | Intelligent Olive Press Simulation"
    );

    glutSetOption(
        GLUT_ACTION_ON_WINDOW_CLOSE,
        GLUT_ACTION_GLUTMAINLOOP_RETURNS
    );

    glClearColor(
        IVORY.r, IVORY.g, IVORY.b, 1.0f
    );

    glDisable(GL_DEPTH_TEST);

    logo_texture = load_logo("assets/Asoura.png");

    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutKeyboardFunc(keyboard);
    glutSpecialFunc(special);
    glutMouseFunc(mouse);
    glutCloseFunc(close_dashboard);
    glutTimerFunc(system_state==2 ? 200 : 33, timer, 0);

    printf("GUI: Asoura dashboard started\n");
    fflush(stdout);

    glutMainLoop();

    FILE *report = fopen("asoura-session-summary.txt", "w");
    if(report){
        fprintf(report,"Asoura - last observed session\n");
        fprintf(report,"QC snapshot available: %s\n",have_status?"yes":"no");
        if(have_status) fprintf(report,"Completed: %d\nOil: %.2f kg\nAlarms: %d\n",status.batches_done,status.total_oil_kg,status.alarms);
        fprintf(report,"Observed pressing ends: %d\nDetected telemetry gaps: %d\n",observed_completions,incomplete_events);
        fprintf(report,"Supervisor event: %s\n",system_message);
        fprintf(report,"Snapshot only; supervisor report is authoritative.\n");
        fclose(report);
    }
    close(telemetry_fd);
    close(gui_fd);

    printf("GUI: dashboard stopped\n");
    fflush(stdout);

    return EXIT_SUCCESS;
}
