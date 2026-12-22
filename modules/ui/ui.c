#include "ui_internal.h"
#include "zcsr/ui_text_edit.h"
#include "zcsr/diagnostics.h"

static ZCSR_UI g_ui_pool[ZCSR_UI_MAX_INSTANCE_COUNT];

/* Approximate advance of the built-in bitmap font in pixels. Precise caret /
 * selection x needs per-glyph metrics, which the runtime does not expose yet;
 * caret and selection use the same advance so they stay aligned. This is a
 * layout approximation, not a font-metric contract. */
#define ZCSR_UI_CARET_ADVANCE_PX 7.0f

static ZCSR_UI* ui_pool_acquire(void)
{
    uint32_t i;
    for (i = 0; i < ZCSR_UI_MAX_INSTANCE_COUNT; ++i) {
        if (!g_ui_pool[i].in_use) return &g_ui_pool[i];
    }
    return NULL;
}

static bool ui_pool_contains(const ZCSR_UI* ui)
{
    uint32_t i;
    for (i = 0; i < ZCSR_UI_MAX_INSTANCE_COUNT; ++i) {
        if (ui == &g_ui_pool[i]) return true;
    }
    return false;
}

ZCSR_Result zcsr_ui_create(const ZCSR_UIConfig* config, ZCSR_UI** out_ui)
{
    ZCSR_UI* ui;
    if (!config || !out_ui) return ZCSR_ERR_NULL_POINTER;
    if (config->max_nodes == 0) return ZCSR_ERR_INVALID_ARGUMENT;
    if (config->max_nodes > ZCSR_UI_MAX_NODE_COUNT ||
        config->event_queue_capacity > ZCSR_UI_MAX_EVENT_COUNT ||
        config->draw_command_capacity > ZCSR_UI_MAX_DRAW_COMMAND_COUNT) {
        ZCSR_LOG_ERROR("ui", "UI capacity exceeds fixed pool");
        return ZCSR_ERR_BUFFER_TOO_SMALL;
    }

    ui = ui_pool_acquire();
    if (!ui) {
        ZCSR_LOG_ERROR("ui", "UI fixed pool exhausted");
        return ZCSR_ERR_OUT_OF_MEMORY;
    }

    memset(ui, 0, sizeof(*ui));
    ui->in_use = true;
    ui->node_capacity = config->max_nodes;
    ui->event_cap = config->event_queue_capacity > 0 ? config->event_queue_capacity : 1;
    ui->draw_cap = config->draw_command_capacity > 0 ? config->draw_command_capacity : 1;
    ui->next_id = 1;
    ui->viewport_w = config->viewport_width;
    ui->viewport_h = config->viewport_height;

    *out_ui = ui;
    ZCSR_LOG_INFO("ui", "UI created (max_nodes=%u)", config->max_nodes);
    return ZCSR_OK;
}

void zcsr_ui_destroy(ZCSR_UI* ui)
{
    if (!ui) return;
    if (!ui_pool_contains(ui) || !ui->in_use) return;
    memset(ui, 0, sizeof(*ui));
    ZCSR_LOG_INFO("ui", "UI destroyed");
}

ZCSR_Result zcsr_ui_set_viewport(ZCSR_UI* ui, float w, float h)
{
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    ui->viewport_w = w;
    ui->viewport_h = h;
    return ZCSR_OK;
}

ZCSR_UI_Node* ui_find_node(ZCSR_UI* ui, ZCSR_NodeId id)
{
    uint32_t i;
    if (!ui || id == ZCSR_NODE_INVALID) return NULL;
    for (i = 0; i < ui->node_count; i++)
        if (ui->nodes[i].id == id) return &ui->nodes[i];
    return NULL;
}

const ZCSR_UI_Node* ui_find_node_c(const ZCSR_UI* ui, ZCSR_NodeId id)
{
    uint32_t i;
    if (!ui || id == ZCSR_NODE_INVALID) return NULL;
    for (i = 0; i < ui->node_count; i++)
        if (ui->nodes[i].id == id) return &ui->nodes[i];
    return NULL;
}

/* Compile-time static component registry (ADMISSION_CONTRACT §2.1, §3.3).
 * The X-macro list below is the single place a built-in component is registered;
 * it expands into the read-only g_ui_components table. The runtime walks this
 * fixed table by numeric func_id only: there is no runtime register/unregister
 * API, no heap registry entry and no string-name lookup. An unregistered
 * func_id fails closed at node creation. Per-component draw dispatch stays in
 * the build_draw_list switch. */
#define UI_COMPONENT_FUNCS(X) \
    X(ZCSR_COMPONENT_PANEL)       \
    X(ZCSR_COMPONENT_BUTTON)      \
    X(ZCSR_COMPONENT_TOGGLE)      \
    X(ZCSR_COMPONENT_SLIDER)      \
    X(ZCSR_COMPONENT_DROPDOWN)     \
    X(ZCSR_COMPONENT_LABEL)        \
    X(ZCSR_COMPONENT_SEPARATOR)    \
    X(ZCSR_COMPONENT_IMAGE)       \
    X(ZCSR_COMPONENT_TEXT_INPUT)   \
    X(ZCSR_COMPONENT_SCROLL_VIEW)

typedef struct { ZCSR_ComponentId id; } ui_component_entry;
static const ui_component_entry g_ui_components[] = {
#define UI_COMPONENT_ENTRY(id) { id },
    UI_COMPONENT_FUNCS(UI_COMPONENT_ENTRY)
#undef UI_COMPONENT_ENTRY
};
#define UI_COMPONENT_COUNT (sizeof(g_ui_components) / sizeof(g_ui_components[0]))

static bool is_valid_component(ZCSR_ComponentId c)
{
    uint32_t i;
    for (i = 0; i < UI_COMPONENT_COUNT; ++i) {
        if (g_ui_components[i].id == c) return true;
    }
    return false;
}

/* Check if child_id is a descendant of ancestor_id */
static bool ui_is_descendant(ZCSR_UI* ui, ZCSR_NodeId child_id, ZCSR_NodeId ancestor_id)
{
    ZCSR_NodeId cur = child_id;
    while (cur != ZCSR_NODE_INVALID) {
        if (cur == ancestor_id) return true;
        ZCSR_UI_Node* n = ui_find_node(ui, cur);
        if (!n) return false;
        cur = n->parent;
    }
    return false;
}

ZCSR_Result zcsr_node_create(ZCSR_UI* ui, ZCSR_ComponentId comp,
                             ZCSR_NodeId parent_id, ZCSR_NodeId* out_id)
{
    ZCSR_UI_Node* n;
    if (!ui || !out_id) return ZCSR_ERR_NULL_POINTER;
    if (!is_valid_component(comp)) {
        ZCSR_LOG_ERROR("ui", "Invalid component id: 0x%X", comp);
        return ZCSR_ERR_INVALID_ARGUMENT;
    }
    if (ui->node_count >= ui->node_capacity) {
        ZCSR_LOG_ERROR("ui", "Node capacity exhausted (%u)", ui->node_capacity);
        return ZCSR_ERR_BUFFER_TOO_SMALL;
    }
    if (parent_id != ZCSR_NODE_INVALID && !ui_find_node(ui, parent_id)) {
        ZCSR_LOG_ERROR("ui", "Parent node not found: %u", parent_id);
        return ZCSR_ERR_NOT_FOUND;
    }

    n = &ui->nodes[ui->node_count++];
    memset(n, 0, sizeof(*n));
    n->id = ui->next_id++;
    n->component = comp;
    n->flags = ZCSR_NODE_VISIBLE | ZCSR_NODE_ENABLED;
    n->visible = true;
    n->enabled = true;
    n->parent = parent_id;
    n->text_cap = ZCSR_UI_TEXT_CAPACITY;
    if (comp == ZCSR_COMPONENT_DROPDOWN) n->int_val = -1;

    /* Default style colors. */
    n->bg_color    = (ZCSR_Color){0.12f, 0.14f, 0.17f, 1.0f};
    n->text_color  = (ZCSR_Color){0.85f, 0.87f, 0.90f, 1.0f};
    n->border_color = (ZCSR_Color){0.25f, 0.28f, 0.33f, 1.0f};
    n->bg_override = false;
    n->text_override = false;
    n->border_override = false;

    if (parent_id != ZCSR_NODE_INVALID) {
        ZCSR_UI_Node* p = ui_find_node(ui, parent_id);
        n->next_sibling = p->first_child;
        p->first_child = n->id;
    }

    *out_id = n->id;
    ZCSR_LOG_DEBUG("ui", "Node created: id=%u, component=0x%X", n->id, comp);
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_destroy(ZCSR_UI* ui, ZCSR_NodeId id)
{
    uint32_t i;

    if (!ui) return ZCSR_ERR_NULL_POINTER;

    /* Check node exists */
    if (!ui_find_node(ui, id)) {
        ZCSR_LOG_WARN("ui", "Destroy failed: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }

    /* Destroy all children first (by id, not pointer, to avoid pointer invalidation) */
    while (true) {
        ZCSR_UI_Node* n = ui_find_node(ui, id);
        if (!n || n->first_child == ZCSR_NODE_INVALID) break;
        zcsr_node_destroy(ui, n->first_child);
    }

    /* Remove from parent's child list */
    {
        ZCSR_UI_Node* n = ui_find_node(ui, id);
        if (!n) return ZCSR_ERR_NOT_FOUND; /* Should not happen */

        if (n->parent != ZCSR_NODE_INVALID) {
            ZCSR_UI_Node* p = ui_find_node(ui, n->parent);
            if (p) {
                ZCSR_NodeId prev_id = ZCSR_NODE_INVALID;
                ZCSR_NodeId c = p->first_child;
                while (c != id && c != ZCSR_NODE_INVALID) {
                    prev_id = c;
                    ZCSR_UI_Node* cn = ui_find_node(ui, c);
                    if (!cn) break; /* Should not happen */
                    c = cn->next_sibling;
                }
                if (c == id) {
                    ZCSR_UI_Node* n2 = ui_find_node(ui, id);
                    if (prev_id != ZCSR_NODE_INVALID) {
                        ZCSR_UI_Node* prev = ui_find_node(ui, prev_id);
                        if (prev) prev->next_sibling = n2 ? n2->next_sibling : ZCSR_NODE_INVALID;
                    } else {
                        p->first_child = n2 ? n2->next_sibling : ZCSR_NODE_INVALID;
                    }
                }
            }
        }

        /* Text is an in-node fixed buffer, moved with node compression, and does
         * not need release.
         * 文本为节点内嵌固定缓冲，随节点压缩一起移动，不需要释放。 */
        n->text_buf[0] = '\0';
        n->text_cap = 0;
    }

    /* Compact array - find index by id */
    for (i = 0; i < ui->node_count; i++) {
        if (ui->nodes[i].id == id) {
            memmove(&ui->nodes[i], &ui->nodes[i+1],
                    (ui->node_count - i - 1) * sizeof(ZCSR_UI_Node));
            break;
        }
    }
    ui->node_count--;

    ZCSR_LOG_DEBUG("ui", "Node destroyed: %u", id);
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_set_rect(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r)
{
    ZCSR_UI_Node* n;
    if (!ui || !r) return ZCSR_ERR_NULL_POINTER;
    n = ui_find_node(ui, id);
    if (!n) return ZCSR_ERR_NOT_FOUND;
    n->local_rect = *r;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_rect(const ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_Rect* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    *out = n->local_rect;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_world_rect(const ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_Rect* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    const ZCSR_UI_Node* self = n;
    float ox = 0, oy = 0;

    if (!n || !out) return ZCSR_ERR_NOT_FOUND;

    /* Walk up parent chain accumulating parent offsets. Width/height belong
     * to the node itself, not to the topmost ancestor. */
    while (n != NULL) {
        ox += n->local_rect.x;
        oy += n->local_rect.y;
        if (n->parent == ZCSR_NODE_INVALID) break;
        n = ui_find_node_c(ui, n->parent);
    }

    out->x = ox;
    out->y = oy;
    out->width = self->local_rect.width;
    out->height = self->local_rect.height;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_set_flags(ZCSR_UI* ui, ZCSR_NodeId id, uint32_t flags)
{
    ZCSR_UI_Node* n = ui_find_node(ui, id);
    if (!n) return ZCSR_ERR_NOT_FOUND;
    n->flags = flags;
    n->visible = (flags & ZCSR_NODE_VISIBLE) != 0;
    n->enabled = (flags & ZCSR_NODE_ENABLED) != 0;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_flags(const ZCSR_UI* ui, ZCSR_NodeId id, uint32_t* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    *out = n->flags;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_set_z_order(ZCSR_UI* ui, ZCSR_NodeId id, int32_t z)
{
    ZCSR_UI_Node* n = ui_find_node(ui, id);
    if (!n) return ZCSR_ERR_NOT_FOUND;
    n->z_order = z;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_set_parent(ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_NodeId new_p)
{
    ZCSR_UI_Node* n;
    ZCSR_NodeId old_parent;

    if (!ui) return ZCSR_ERR_NULL_POINTER;

    n = ui_find_node(ui, id);
    if (!n) {
        ZCSR_LOG_ERROR("ui", "set_parent: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }

    if (new_p == id) {
        ZCSR_LOG_ERROR("ui", "Cannot set node as own parent: %u", id);
        return ZCSR_ERR_INVALID_ARGUMENT;
    }

    /* Check new parent exists */
    if (new_p != ZCSR_NODE_INVALID && !ui_find_node(ui, new_p)) {
        ZCSR_LOG_ERROR("ui", "set_parent: new parent not found: %u", new_p);
        return ZCSR_ERR_NOT_FOUND;
    }

    /* Check for cycle: new_parent must not be a descendant of id */
    if (new_p != ZCSR_NODE_INVALID && ui_is_descendant(ui, new_p, id)) {
        ZCSR_LOG_ERROR("ui", "Cannot set parent: would create cycle (%u -> %u)", id, new_p);
        return ZCSR_ERR_INVALID_ARGUMENT;
    }

    old_parent = n->parent;

    /* If parent is unchanged, do nothing */
    if (old_parent == new_p) return ZCSR_OK;

    /* Step 1: Remove from old parent's child list */
    if (old_parent != ZCSR_NODE_INVALID) {
        ZCSR_UI_Node* p = ui_find_node(ui, old_parent);
        if (p) {
            ZCSR_NodeId prev_id = ZCSR_NODE_INVALID;
            ZCSR_NodeId c = p->first_child;
            while (c != id && c != ZCSR_NODE_INVALID) {
                prev_id = c;
                ZCSR_UI_Node* cn = ui_find_node(ui, c);
                if (!cn) break;
                c = cn->next_sibling;
            }
            if (c == id) {
                ZCSR_UI_Node* n2 = ui_find_node(ui, id);
                if (prev_id != ZCSR_NODE_INVALID) {
                    ZCSR_UI_Node* prev = ui_find_node(ui, prev_id);
                    if (prev) prev->next_sibling = n2 ? n2->next_sibling : ZCSR_NODE_INVALID;
                } else {
                    p->first_child = n2 ? n2->next_sibling : ZCSR_NODE_INVALID;
                }
            }
        }
    }

    /* Step 2: Add to new parent's child list */
    if (new_p != ZCSR_NODE_INVALID) {
        ZCSR_UI_Node* p = ui_find_node(ui, new_p);
        if (p) {
            n->next_sibling = p->first_child;
            p->first_child = id;
        }
    } else {
        n->next_sibling = ZCSR_NODE_INVALID;
    }

    /* Step 3: Update parent pointer */
    n->parent = new_p;

    ZCSR_LOG_DEBUG("ui", "Node %u parent changed: %u -> %u", id, old_parent, new_p);
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_component_id(const ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_ComponentId* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    *out = n->component;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_parent(const ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_NodeId* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    *out = n->parent;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_child_count(const ZCSR_UI* ui, ZCSR_NodeId id, uint32_t* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    uint32_t count = 0;
    ZCSR_NodeId c;
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    c = n->first_child;
    while (c != ZCSR_NODE_INVALID) {
        count++;
        const ZCSR_UI_Node* cn = ui_find_node_c(ui, c);
        if (!cn) break;
        c = cn->next_sibling;
    }
    *out = count;
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_child_at(const ZCSR_UI* ui, ZCSR_NodeId id, uint32_t idx, ZCSR_NodeId* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    ZCSR_NodeId c;
    uint32_t i = 0;
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    c = n->first_child;
    while (c != ZCSR_NODE_INVALID) {
        if (i == idx) { *out = c; return ZCSR_OK; }
        i++;
        const ZCSR_UI_Node* cn = ui_find_node_c(ui, c);
        if (!cn) break;
        c = cn->next_sibling;
    }
    return ZCSR_ERR_NOT_FOUND;
}

/* Move focus from the previous node to `id`, keeping the per-node focused
 * flag in sync with focus_id (the draw path reads n->focused). */
static void ui_apply_focus(ZCSR_UI* ui, ZCSR_NodeId id)
{
    ZCSR_UI_Node* prev = ui_find_node(ui, ui->focus_id);
    ZCSR_UI_Node* cur = ui_find_node(ui, id);
    if (prev != NULL) prev->focused = false;
    if (cur != NULL) {
        cur->focused = true;
        cur->text_anchor = cur->caret_byte;   /* a new focus starts collapsed */
    }
    ui->focus_id = id;
}

ZCSR_Result zcsr_ui_set_focus(ZCSR_UI* ui, ZCSR_NodeId id)
{
    ZCSR_UI_Node* prev;
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    if (id == ZCSR_NODE_INVALID) {
        prev = ui_find_node(ui, ui->focus_id);
        if (prev != NULL) prev->focused = false;
        ui->focus_id = ZCSR_NODE_INVALID;
        return ZCSR_OK;
    }
    if (!ui_find_node(ui, id)) return ZCSR_ERR_NOT_FOUND;
    ui_apply_focus(ui, id);
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_focus(const ZCSR_UI* ui, ZCSR_NodeId* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    *out = ui->focus_id;
    return ZCSR_OK;
}

ZCSR_Result ui_emit_event(ZCSR_UI* ui, ZCSR_EventTypeEnum type, ZCSR_NodeId src,
                          ZCSR_ComponentId comp, const ZCSR_EventPayload* payload)
{
    uint32_t tail;
    if (ui->event_count >= ui->event_cap) {
        ZCSR_LOG_WARN("ui", "Event queue full, dropping event %d", type);
        ui->dropped_events++;
        return ZCSR_ERR_QUEUE_FULL;
    }
    tail = (ui->event_head + ui->event_count) % ui->event_cap;
    memset(&ui->events[tail], 0, sizeof(ui->events[tail]));
    ui->events[tail].type = type;
    ui->events[tail].source_node = src;
    ui->events[tail].source_component = comp;
    ui->events[tail].sequence = ui->event_sequence++;
    if (payload != NULL) ui->events[tail].payload = *payload;
    ui->event_count++;
    return ZCSR_OK;
}

/* ---- Payload builders: copy the node's committed state into the event so a
 * poll consumer does not reach back into the mutable node. ---- */
static void payload_from_toggle(const ZCSR_UI_Node* n, ZCSR_EventPayload* p)
{
    memset(p, 0, sizeof(*p));
    p->data.toggle.value = n->bool_val;
}

static void payload_from_slider(const ZCSR_UI_Node* n, ZCSR_EventPayload* p)
{
    float range = n->float_max - n->float_min;
    memset(p, 0, sizeof(*p));
    p->data.slider.value = n->float_val;
    p->data.slider.normalized = range > 0.001f ? (n->float_val - n->float_min) / range : 0.5f;
}

static void payload_from_dropdown(const ZCSR_UI_Node* n, ZCSR_EventPayload* p)
{
    memset(p, 0, sizeof(*p));
    p->data.dropdown.selected_index = n->int_val;
    p->data.dropdown.item_count = n->item_count;
}

static void payload_from_text(const ZCSR_UI_Node* n, ZCSR_EventPayload* p)
{
    uint32_t len = (uint32_t)strlen(n->text_buf);
    uint32_t start = n->text_anchor < n->caret_byte ? n->text_anchor : n->caret_byte;
    uint32_t end = n->text_anchor < n->caret_byte ? n->caret_byte : n->text_anchor;
    memset(p, 0, sizeof(*p));
    p->data.text.utf8 = n->text_buf;
    p->data.text.byte_length = len;
    p->data.text.cursor_byte = n->caret_byte;
    p->data.text.selection_start_byte = start;
    p->data.text.selection_end_byte = end;
}

static void payload_from_scroll(const ZCSR_UI_Node* n, ZCSR_EventPayload* p)
{
    memset(p, 0, sizeof(*p));
    p->data.scroll.offset_x = n->scroll_x;
    p->data.scroll.offset_y = n->scroll_y;
    p->data.scroll.content_width = n->content_w;
    p->data.scroll.content_height = n->content_h;
}

ZCSR_Result zcsr_ui_poll_event(ZCSR_UI* ui, ZCSR_UIEvent* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    if (ui->event_count == 0) return ZCSR_ERR_NOT_FOUND;
    *out = ui->events[ui->event_head];
    ui->event_head = (ui->event_head + 1) % ui->event_cap;
    ui->event_count--;
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_peek_event(const ZCSR_UI* ui, ZCSR_UIEvent* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    if (ui->event_count == 0) return ZCSR_ERR_NOT_FOUND;
    *out = ui->events[ui->event_head];
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_clear_events(ZCSR_UI* ui)
{
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    ui->event_head = 0;
    ui->event_count = 0;
    return ZCSR_OK;
}

/* ---- Text editing: the node only stores bytes; the algorithm lives in
 * zcsr/ui_text_edit.h so UIM and the engine cannot drift apart again. ---- */
static zcsr_text_edit node_text_view(ZCSR_UI_Node* n)
{
    zcsr_text_edit e;
    e.data = n->text_buf;
    /* text_cap is the array size (bytes), so the payload limit is one less:
     * the terminator still has to fit. */
    e.capacity = n->text_cap > 0 ? (size_t)n->text_cap - 1u : 0u;
    e.length = strlen(n->text_buf);
    e.cursor = n->caret_byte <= e.length ? n->caret_byte : e.length;
    e.anchor = n->text_anchor <= e.length ? n->text_anchor : e.cursor;
    e.read_only = n->read_only;
    return e;
}

static void node_text_store(ZCSR_UI_Node* n, const zcsr_text_edit* e)
{
    n->caret_byte = (uint32_t)e->cursor;
    n->text_anchor = (uint32_t)e->anchor;
}

/* Hit test: topmost visible enabled node at (x,y), ignoring separator/label/panel background. */
static ZCSR_NodeId hit_test(ZCSR_UI* ui, float x, float y)
{
    int i;
    ZCSR_NodeId best = ZCSR_NODE_INVALID;
    int best_z = -1000000;
    /* Reverse iteration makes later nodes win z ties; otherwise higher z wins. */
    for (i = (int)ui->node_count - 1; i >= 0; i--) {
        ZCSR_UI_Node* n = &ui->nodes[i];
        ZCSR_Rect r;
        if (!n->visible) continue;
        /* Skip non-interactive for hit test. */
        if (n->component == ZCSR_COMPONENT_SEPARATOR ||
            n->component == ZCSR_COMPONENT_LABEL ||
            n->component == ZCSR_COMPONENT_PANEL ||
            n->component == ZCSR_COMPONENT_IMAGE)
            continue;
        /* Hit test in world space so nested nodes honor parent offsets. */
        if (zcsr_node_get_world_rect(ui, n->id, &r) != ZCSR_OK) continue;
        if (x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height) {
            if (n->z_order > best_z) {
                best_z = n->z_order;
                best = n->id;
            }
        }
    }
    return best;
}

ZCSR_Result zcsr_ui_process_input(ZCSR_UI* ui, const ZCSR_Input* in)
{
    ZCSR_UI_Node* n;
    ZCSR_NodeId hit;
    if (!ui || !in) return ZCSR_ERR_NULL_POINTER;

    switch (in->type) {
    case ZCSR_INPUT_POINTER_MOVE:
        /* Update hover. */
        for (uint32_t i = 0; i < ui->node_count; i++)
            ui->nodes[i].hovered = false;
        hit = hit_test(ui, in->pointer_position.x, in->pointer_position.y);
        n = ui_find_node(ui, hit);
        if (n) n->hovered = true;

        /* Slider drag while captured. Pointer coordinates are world space, so
         * the fraction is derived from the world rect, not the local rect. */
        if (ui->pressed_id != ZCSR_NODE_INVALID) {
            n = ui_find_node(ui, ui->pressed_id);
            if (n && n->component == ZCSR_COMPONENT_SLIDER && n->enabled) {
                ZCSR_Rect wr;
                if (zcsr_node_get_world_rect(ui, n->id, &wr) == ZCSR_OK && wr.width > 0.0f) {
                    float t = (in->pointer_position.x - wr.x) / wr.width;
                    if (t < 0) t = 0;
                    if (t > 1) t = 1;
                    n->float_val = n->float_min + t * (n->float_max - n->float_min);
                    {
                        ZCSR_EventPayload p;
                        payload_from_slider(n, &p);
                        (void)ui_emit_event(ui, ZCSR_EVENT_SLIDER_CHANGED, n->id, n->component, &p);
                    }
                }
            }
        }

        /* ScrollView thumb drag while captured. */
        if (ui->scroll_capture_id != ZCSR_NODE_INVALID) {
            n = ui_find_node(ui, ui->scroll_capture_id);
            if (n && n->component == ZCSR_COMPONENT_SCROLL_VIEW) {
                float dx = in->pointer_position.y - ui->scroll_capture_start_y;
                float view_h = n->local_rect.height;
                float content_h = n->content_h;
                float thumb_h = content_h > view_h ? view_h * (view_h / content_h) : view_h;
                float track_h = view_h - thumb_h;
                if (track_h > 0) {
                    float total_range = content_h - view_h;
                    n->scroll_y = ui->scroll_capture_start_offset + dx * total_range / track_h;
                    if (n->scroll_y < 0) n->scroll_y = 0;
                    if (n->scroll_y > total_range) n->scroll_y = total_range;
                    {
                        ZCSR_EventPayload p;
                        payload_from_scroll(n, &p);
                        (void)ui_emit_event(ui, ZCSR_EVENT_SCROLL_CHANGED, n->id, n->component, &p);
                    }
                }
            }
        }
        break;

    case ZCSR_INPUT_POINTER_DOWN:
        if (in->pointer_button == ZCSR_POINTER_LEFT) {
            /* Dropdown popup dismissal / row selection takes priority. */
            {
                uint32_t di;
                for (di = 0; di < ui->node_count; di++) {
                    ZCSR_UI_Node* d = &ui->nodes[di];
                    ZCSR_Rect dw;
                    float row_h = 24.0f;
                    float popup_h;
                    float px, py, pw;
                    float mx, my;
                    if (d->component != ZCSR_COMPONENT_DROPDOWN || !d->popup_open) continue;
                    /* Hit test in world space: the popup hangs off the node's
                     * world rect, so nested parents' offsets accumulate correctly. */
                    if (zcsr_node_get_world_rect(ui, d->id, &dw) != ZCSR_OK) continue;
                    popup_h = d->item_count * row_h;
                    if (d->popup_max_h > 0 && popup_h > d->popup_max_h) popup_h = d->popup_max_h;
                    px = dw.x;
                    py = dw.y + dw.height;
                    pw = dw.width;
                    mx = in->pointer_position.x;
                    my = in->pointer_position.y;
                    /* Click inside a popup row? */
                    if (mx >= px && mx < px + pw && my >= py && my < py + popup_h &&
                        d->enabled) {
                        uint32_t row = (uint32_t)((my - py) / row_h);
                        if (row < d->item_count) {
                            ZCSR_EventPayload p;
                            d->int_val = (int32_t)row;
                            d->popup_open = false;
                            payload_from_dropdown(d, &p);
                            (void)ui_emit_event(ui, ZCSR_EVENT_DROPDOWN_CHANGED, d->id, d->component, &p);
                            (void)ui_emit_event(ui, ZCSR_EVENT_DROPDOWN_CLOSED, d->id, d->component, &p);
                            ui->pressed_id = ZCSR_NODE_INVALID;
                            ui->captured_pointer = 0;
                            return ZCSR_OK;
                        }
                    }
                    /* Click outside the dropdown button AND popup -> close. */
                    if (! (mx >= dw.x && mx < dw.x + dw.width &&
                           my >= dw.y && my < dw.y + dw.height)) {
                        ZCSR_EventPayload p;
                        d->popup_open = false;
                        payload_from_dropdown(d, &p);
                        (void)ui_emit_event(ui, ZCSR_EVENT_DROPDOWN_CLOSED, d->id, d->component, &p);
                    }
                }
            }
            hit = hit_test(ui, in->pointer_position.x, in->pointer_position.y);
            n = ui_find_node(ui, hit);
            if (n && n->enabled) {
                n->pressed = true;
                ui->pressed_id = hit;
                ui_apply_focus(ui, hit);
                ui->captured_pointer = in->pointer_id;
                /* Slider: set value immediately (world-space pointer). */
                if (n->component == ZCSR_COMPONENT_SLIDER) {
                    ZCSR_Rect wr;
                    if (zcsr_node_get_world_rect(ui, n->id, &wr) == ZCSR_OK && wr.width > 0.0f) {
                        float t = (in->pointer_position.x - wr.x) / wr.width;
                        if (t < 0) t = 0;
                        if (t > 1) t = 1;
                        n->float_val = n->float_min + t * (n->float_max - n->float_min);
                        {
                            ZCSR_EventPayload p;
                            payload_from_slider(n, &p);
                            (void)ui_emit_event(ui, ZCSR_EVENT_SLIDER_CHANGED, n->id, n->component, &p);
                        }
                    }
                }
                /* ScrollView: check if clicking the scrollbar thumb. The bar sits
                 * at the right edge of the world rect so nested offsets stay correct. */
                if (n->component == ZCSR_COMPONENT_SCROLL_VIEW) {
                    ZCSR_Rect wr;
                    if (zcsr_node_get_world_rect(ui, n->id, &wr) == ZCSR_OK &&
                        n->content_h > wr.height) {
                        float bar_x = wr.x + wr.width - 8.0f;
                        if (in->pointer_position.x >= bar_x) {
                            ui->scroll_capture_id = hit;
                            ui->scroll_capture_start_y = in->pointer_position.y;
                            ui->scroll_capture_start_offset = n->scroll_y;
                            ui->pressed_id = ZCSR_NODE_INVALID; /* don't treat as button press */
                        }
                    }
                }
            }
        }
        break;

    case ZCSR_INPUT_POINTER_UP:
        n = ui_find_node(ui, ui->pressed_id);
        if (n) {
            n->pressed = false;
            hit = hit_test(ui, in->pointer_position.x, in->pointer_position.y);
            if (hit == n->id && n->enabled) {
                if (n->component == ZCSR_COMPONENT_BUTTON) {
                    (void)ui_emit_event(ui, ZCSR_EVENT_BUTTON_CLICKED, n->id, n->component, NULL);
                } else if (n->component == ZCSR_COMPONENT_TOGGLE) {
                    ZCSR_EventPayload p;
                    n->bool_val = !n->bool_val;
                    payload_from_toggle(n, &p);
                    (void)ui_emit_event(ui, ZCSR_EVENT_TOGGLE_CHANGED, n->id, n->component, &p);
                } else if (n->component == ZCSR_COMPONENT_DROPDOWN) {
                    ZCSR_EventPayload p;
                    n->popup_open = !n->popup_open;
                    payload_from_dropdown(n, &p);
                    (void)ui_emit_event(ui, n->popup_open ? ZCSR_EVENT_DROPDOWN_OPENED : ZCSR_EVENT_DROPDOWN_CLOSED,
                                         n->id, n->component, &p);
                }
            }
        }
        ui->pressed_id = ZCSR_NODE_INVALID;
        ui->scroll_capture_id = ZCSR_NODE_INVALID;
        ui->captured_pointer = 0;
        break;

    case ZCSR_INPUT_POINTER_WHEEL: {
        ZCSR_NodeId sv = hit_test(ui, in->pointer_position.x, in->pointer_position.y);
        n = ui_find_node(ui, sv);
        if (n && n->component == ZCSR_COMPONENT_SCROLL_VIEW && n->enabled) {
            float max_sy = n->content_h - n->local_rect.height;
            float max_sx = n->content_w - n->local_rect.width;
            n->scroll_y += in->wheel_y * 32.0f;
            n->scroll_x += in->wheel_x * 32.0f;
            if (n->scroll_y < 0) n->scroll_y = 0;
            if (max_sy > 0 && n->scroll_y > max_sy) n->scroll_y = max_sy;
            if (n->scroll_x < 0) n->scroll_x = 0;
            if (max_sx > 0 && n->scroll_x > max_sx) n->scroll_x = max_sx;
            {
                ZCSR_EventPayload p;
                payload_from_scroll(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_SCROLL_CHANGED, n->id, n->component, &p);
            }
        }
        break;
    }

    case ZCSR_INPUT_KEY_DOWN: {
        n = ui_find_node(ui, ui->focus_id);
        if (!n || !n->enabled) break;
        if (n->component == ZCSR_COMPONENT_BUTTON) {
            if (in->key == ZCSR_UI_KEY_ENTER || in->key == ZCSR_UI_KEY_SPACE)
                (void)ui_emit_event(ui, ZCSR_EVENT_BUTTON_CLICKED, n->id, n->component, NULL);
        } else if (n->component == ZCSR_COMPONENT_TOGGLE) {
            if (in->key == ZCSR_UI_KEY_ENTER || in->key == ZCSR_UI_KEY_SPACE) {
                ZCSR_EventPayload p;
                n->bool_val = !n->bool_val;
                payload_from_toggle(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_TOGGLE_CHANGED, n->id, n->component, &p);
            }
        } else if (n->component == ZCSR_COMPONENT_DROPDOWN) {
            if (in->key == ZCSR_UI_KEY_ENTER || in->key == ZCSR_UI_KEY_SPACE) {
                ZCSR_EventPayload p;
                n->popup_open = !n->popup_open;
                payload_from_dropdown(n, &p);
                (void)ui_emit_event(ui, n->popup_open ? ZCSR_EVENT_DROPDOWN_OPENED : ZCSR_EVENT_DROPDOWN_CLOSED,
                                     n->id, n->component, &p);
            }
        } else if (n->component == ZCSR_COMPONENT_SLIDER) {
            float step = n->float_step > 0 ? n->float_step : (n->float_max - n->float_min) * 0.1f;
            if (in->key == ZCSR_UI_KEY_LEFT || in->key == ZCSR_UI_KEY_DOWN)
                n->float_val -= step;
            if (in->key == ZCSR_UI_KEY_RIGHT || in->key == ZCSR_UI_KEY_UP)
                n->float_val += step;
            if (in->key == ZCSR_UI_KEY_HOME) n->float_val = n->float_min;
            if (in->key == ZCSR_UI_KEY_END) n->float_val = n->float_max;
            if (n->float_val < n->float_min) n->float_val = n->float_min;
            if (n->float_val > n->float_max) n->float_val = n->float_max;
            {
                ZCSR_EventPayload p;
                payload_from_slider(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_SLIDER_CHANGED, n->id, n->component, &p);
            }
        } else if (n->component == ZCSR_COMPONENT_TEXT_INPUT) {
            if (in->key == ZCSR_UI_KEY_ENTER) {
                ZCSR_EventPayload p;
                payload_from_text(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_TEXT_SUBMITTED, n->id, n->component, &p);
            } else if (in->key == ZCSR_UI_KEY_ESCAPE) {
                ZCSR_EventPayload p;
                payload_from_text(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_TEXT_CANCELLED, n->id, n->component, &p);
            } else if (n->text_cap > 0) {
                zcsr_text_edit te = node_text_view(n);
                bool changed = false;
                switch (in->key) {
                case ZCSR_UI_KEY_BACKSPACE:
                    (void)zcsr_text_backspace(&te, &changed);
                    break;
                case ZCSR_UI_KEY_DELETE:
                    (void)zcsr_text_delete_forward(&te, &changed);
                    break;
                case ZCSR_UI_KEY_LEFT:
                    zcsr_text_move_cursor(&te, -1);
                    break;
                case ZCSR_UI_KEY_RIGHT:
                    zcsr_text_move_cursor(&te, 1);
                    break;
                case ZCSR_UI_KEY_HOME:
                    zcsr_text_cursor_home(&te);
                    break;
                case ZCSR_UI_KEY_END:
                    zcsr_text_cursor_end(&te);
                    break;
                default:
                    break;
                }
                node_text_store(n, &te);
                if (changed) {
                    ZCSR_EventPayload p;
                    payload_from_text(n, &p);
                    (void)ui_emit_event(ui, ZCSR_EVENT_TEXT_CHANGED, n->id, n->component, &p);
                }
            }
        }
        break;
    }

    case ZCSR_INPUT_TEXT: {
        n = ui_find_node(ui, ui->focus_id);
        if (n && n->component == ZCSR_COMPONENT_TEXT_INPUT && n->enabled && n->text_cap > 0) {
            zcsr_text_edit te = node_text_view(n);
            if (zcsr_text_insert(&te, in->text_utf8, in->text_bytes) == ZCSR_TEXT_OK) {
                ZCSR_EventPayload p;
                node_text_store(n, &te);
                payload_from_text(n, &p);
                (void)ui_emit_event(ui, ZCSR_EVENT_TEXT_CHANGED, n->id, n->component, &p);
            }
        }
        break;
    }

    default: break;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_release_pointer(ZCSR_UI* ui, uint32_t pid)
{
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    if (ui->captured_pointer == pid) ui->captured_pointer = 0;
    return ZCSR_OK;
}

/* Fixed draw-list pool: when full, the overflowing command is dropped and
 * counted instead of silently overwriting the last slot. */
static bool draw_pool_full(ZCSR_UI* ui)
{
    if (ui->draw_count >= ui->draw_cap) {
        ui->dropped_draw++;
        return true;
    }
    return false;
}

/* Helper: push a RECT draw command. */
static void push_rect(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r,
                      ZCSR_Color c, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_RECT;
    cmd->source_node = id;
    cmd->rect = *r;
    cmd->color = c;
    cmd->layer = layer;
}

static void push_border(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r,
                        float thick, ZCSR_Color c, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_BORDER;
    cmd->source_node = id;
    cmd->rect = *r;
    cmd->thickness = thick;
    cmd->color = c;
    cmd->layer = layer;
}

static void push_image(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r,
                       uint32_t key, const ZCSR_Rect* uv, ZCSR_Color tint,
                       int32_t fit, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_IMAGE;
    cmd->source_node = id;
    cmd->rect = *r;
    cmd->color = tint;
    cmd->resource_key = key;
    cmd->uv_rect = *uv;
    cmd->image_fit = fit;
    cmd->layer = layer;
}

static void push_text(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r,
                      const char* utf8, uint32_t bytes, ZCSR_Color c, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_TEXT;
    cmd->source_node = id;
    cmd->rect = *r;
    cmd->text_utf8 = utf8;
    cmd->text_bytes = bytes;
    cmd->color = c;
    cmd->layer = layer;
}

static void push_clip_push(ZCSR_UI* ui, ZCSR_NodeId id, const ZCSR_Rect* r, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_CLIP_PUSH;
    cmd->source_node = id;
    cmd->rect = *r;
    cmd->layer = layer;
}

static void push_clip_pop(ZCSR_UI* ui, ZCSR_NodeId id, int32_t layer)
{
    ZCSR_DrawCommand* cmd;
    if (draw_pool_full(ui)) return;
    cmd = &ui->draw_cmds[ui->draw_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = ZCSR_DRAW_CLIP_POP;
    cmd->source_node = id;
    cmd->layer = layer;
}

/* ---- Style helpers: caller overrides must survive hover/pressed states. ---- */
static ZCSR_Color ui_bg_color(const ZCSR_UI_Node* n, ZCSR_Color fallback)
{
    return n->bg_override ? n->bg_color : fallback;
}

static ZCSR_Color ui_border_color(const ZCSR_UI_Node* n)
{
    static const ZCSR_Color border_default = {0.25f, 0.28f, 0.33f, 1.0f};
    return n->border_override ? n->border_color : border_default;
}

static ZCSR_Color ui_text_color(const ZCSR_UI_Node* n)
{
    static const ZCSR_Color text_default = {0.85f, 0.87f, 0.90f, 1.0f};
    return n->text_override ? n->text_color : text_default;
}

ZCSR_Result zcsr_ui_build_draw_list(ZCSR_UI* ui)
{
    uint32_t i, j, k, node_count;
    uint16_t draw_order[ZCSR_UI_MAX_NODE_COUNT];
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    ui->draw_count = 0;

    /* Stable order by layer: lower layers draw first, higher layers on top.
     * Equal layers keep node creation order. The GL backend consumes commands
     * in array order, so this is the single place that defines visual z-order. */
    node_count = ui->node_count;
    if (node_count > ZCSR_UI_MAX_NODE_COUNT) node_count = ZCSR_UI_MAX_NODE_COUNT;
    for (i = 0; i < node_count; i++) draw_order[i] = (uint16_t)i;
    for (i = 1; i < node_count; i++) {
        uint16_t key = draw_order[i];
        int32_t key_layer = ui->nodes[key].z_order;
        j = i;
        while (j > 0 && ui->nodes[draw_order[j - 1]].z_order > key_layer) {
            draw_order[j] = draw_order[j - 1];
            j--;
        }
        draw_order[j] = key;
    }

    static const ZCSR_Color bg_color    = {0.12f, 0.14f, 0.17f, 1.0f};
    static const ZCSR_Color bg_hover    = {0.17f, 0.19f, 0.22f, 1.0f};
    static const ZCSR_Color bg_pressed  = {0.22f, 0.20f, 0.18f, 1.0f};
    static const ZCSR_Color border_col  = {0.25f, 0.28f, 0.33f, 1.0f};
    static const ZCSR_Color text_col    = {0.85f, 0.87f, 0.90f, 1.0f};
    static const ZCSR_Color track_col   = {0.18f, 0.20f, 0.24f, 1.0f};
    static const ZCSR_Color knob_col    = {0.55f, 0.58f, 0.62f, 1.0f};
    static const ZCSR_Color knob_on     = {0.20f, 0.60f, 0.35f, 1.0f};
    static const ZCSR_Color knob_off    = {0.30f, 0.30f, 0.35f, 1.0f};
    static const ZCSR_Color caret_col   = {0.85f, 0.87f, 0.90f, 1.0f};

    for (k = 0; k < node_count; k++) {
        ZCSR_UI_Node* n = &ui->nodes[draw_order[k]];
        if (!n->visible) continue;
        ZCSR_Rect r;
        int32_t layer = n->z_order;
        if (zcsr_node_get_world_rect(ui, n->id, &r) != ZCSR_OK) continue;

        switch (n->component) {
        /* ---- Panel: solid background + border ---- */
        case ZCSR_COMPONENT_PANEL: {
            ZCSR_Color c = ui_bg_color(n, bg_color);
            if (!n->bg_override && n->hovered) c = bg_hover;
            push_rect(ui, n->id, &r, c, layer);
            push_border(ui, n->id, &r, 1.0f, ui_border_color(n), layer);
            break;
        }

        /* ---- Button: bg + text + border, hover/pressed tint ---- */
        case ZCSR_COMPONENT_BUTTON: {
            ZCSR_Color c = ui_bg_color(n, n->pressed ? bg_pressed : (n->hovered ? bg_hover : bg_color));
            push_rect(ui, n->id, &r, c, layer);
            if (n->text_buf[0] != '\0')
                push_text(ui, n->id, &r, n->text_buf, (uint32_t)strlen(n->text_buf), ui_text_color(n), layer);
            push_border(ui, n->id, &r, 1.0f, ui_border_color(n), layer);
            break;
        }

        /* ---- Toggle: label text + track + knob ---- */
        case ZCSR_COMPONENT_TOGGLE: {
            /* Label text on left */
            ZCSR_Rect label_rect = { r.x, r.y, r.width - 70.0f, r.height };
            if (n->text_buf[0] != '\0')
                push_text(ui, n->id, &label_rect, n->text_buf, (uint32_t)strlen(n->text_buf), text_col, layer);
            /* Track on right */
            ZCSR_Rect track = { r.x + r.width - 60.0f, r.y + (r.height - 20.0f) * 0.5f, 50.0f, 20.0f };
            push_rect(ui, n->id, &track, n->bool_val ? knob_on : knob_off, layer);
            /* Knob */
            float knob_x = n->bool_val ? (track.x + track.width - 18.0f) : (track.x + 2.0f);
            ZCSR_Rect knob = { knob_x, track.y + 2.0f, 16.0f, 16.0f };
            push_rect(ui, n->id, &knob, knob_col, layer + 1);
            break;
        }

        /* ---- Slider: track + knob + value text ---- */
        case ZCSR_COMPONENT_SLIDER: {
            /* Track */
            float cy = r.y + r.height * 0.5f;
            ZCSR_Rect track = { r.x, cy - 3.0f, r.width, 6.0f };
            push_rect(ui, n->id, &track, track_col, layer);
            /* Knob position */
            float range = n->float_max - n->float_min;
            float frac = range > 0.001f ? (n->float_val - n->float_min) / range : 0.5f;
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            float knob_x = r.x + frac * r.width;
            ZCSR_Rect knob = { knob_x - 6.0f, cy - 8.0f, 12.0f, 16.0f };
            push_rect(ui, n->id, &knob, n->hovered ? bg_hover : knob_col, layer + 1);
            break;
        }

        /* ---- Dropdown: bg + selected text + border + popup ---- */
        case ZCSR_COMPONENT_DROPDOWN: {
            push_rect(ui, n->id, &r, n->pressed ? bg_pressed : (n->hovered ? bg_hover : bg_color), layer);
            if (n->int_val >= 0 && n->int_val < (int32_t)n->item_count)
                push_text(ui, n->id, &r, n->items[n->int_val], (uint32_t)strlen(n->items[n->int_val]), text_col, layer);
            push_border(ui, n->id, &r, 1.0f, border_col, layer);

            /* Popup */
            if (n->popup_open) {
                float row_h = 24.0f;
                float popup_h = n->item_count * row_h;
                if (n->popup_max_h > 0 && popup_h > n->popup_max_h) popup_h = n->popup_max_h;
                ZCSR_Rect pr = { r.x, r.y + r.height, r.width, popup_h };
                push_clip_push(ui, n->id, &pr, layer + 1);
                ZCSR_Color pop_bg = {0.10f, 0.12f, 0.15f, 1.0f};
                push_rect(ui, n->id, &pr, pop_bg, layer + 1);
                ZCSR_Color pop_border = {0.30f, 0.60f, 0.90f, 1.0f};
                push_border(ui, n->id, &pr, 1.0f, pop_border, layer + 1);
                uint32_t ri;
                for (ri = 0; ri < n->item_count; ri++) {
                    ZCSR_Rect row = { r.x, r.y + r.height + ri * row_h, r.width, row_h };
                    bool sel = ((int32_t)ri == n->int_val);
                    ZCSR_Color rc = sel ? (ZCSR_Color){0.18f,0.30f,0.55f,1.0f}
                                         : (ZCSR_Color){0.13f,0.15f,0.18f,1.0f};
                    push_rect(ui, n->id, &row, rc, layer + 2);
                    push_text(ui, n->id, &row, n->items[ri], (uint32_t)strlen(n->items[ri]), text_col, layer + 2);
                }
                push_clip_pop(ui, n->id, layer + 1);
            }
            break;
        }

        /* ---- Label: text only, no bg/border ---- */
        case ZCSR_COMPONENT_LABEL: {
            if (n->text_buf[0] != '\0')
                push_text(ui, n->id, &r, n->text_buf, (uint32_t)strlen(n->text_buf), ui_text_color(n), layer);
            break;
        }

        /* ---- Separator: thin line ---- */
        case ZCSR_COMPONENT_SEPARATOR: {
            ZCSR_Rect line;
            if (r.height > r.width) { /* vertical */
                line.x = r.x + r.width * 0.5f - 1.0f;
                line.y = r.y; line.width = 2.0f; line.height = r.height;
            } else { /* horizontal */
                line.x = r.x; line.y = r.y + r.height * 0.5f - 1.0f;
                line.width = r.width; line.height = 2.0f;
            }
            push_rect(ui, n->id, &line, border_col, layer);
            break;
        }

        /* ---- Image: push a real texture command when a resource key exists;
         * otherwise draw the missing-image style.
         * ---- Image: 有资源键就推真纹理命令，没有才画"缺图"样式 ---- */
        case ZCSR_COMPONENT_IMAGE: {
            if (n->resource_key != 0u) {
                /* When UV is unset, sample the whole image (1,1), avoiding 0,0
                 * that would make it fully transparent.
                 * 未设置 UV 时按整图采样（1,1），避免 0,0 导致全透明 */
                ZCSR_Rect uv;
                uv.x = n->uv_x;
                uv.y = n->uv_y;
                uv.width  = (n->uv_w > 0.0f) ? n->uv_w : 1.0f;
                uv.height = (n->uv_h > 0.0f) ? n->uv_h : 1.0f;
                push_image(ui, n->id, &r, n->resource_key, &uv, ui_bg_color(n, bg_color),
                           n->fit_mode, layer);
            } else {
                push_rect(ui, n->id, &r, (ZCSR_Color){0.08f,0.09f,0.11f,1.0f}, layer);
                push_border(ui, n->id, &r, 1.0f, border_col, layer);
            }
            break;
        }

        /* ---- TextInput: bg + selection + text + caret ---- */
        case ZCSR_COMPONENT_TEXT_INPUT: {
            const float caret_advance = ZCSR_UI_CARET_ADVANCE_PX;
            uint32_t sel_start = n->text_anchor < n->caret_byte ? n->text_anchor : n->caret_byte;
            uint32_t sel_end = n->text_anchor < n->caret_byte ? n->caret_byte : n->text_anchor;
            push_rect(ui, n->id, &r, n->focused ? (ZCSR_Color){0.10f,0.13f,0.18f,1.0f} : bg_color, layer);
            if (n->text_buf[0] != '\0')
                push_text(ui, n->id, &r, n->text_buf, (uint32_t)strlen(n->text_buf), text_col, layer);
            push_border(ui, n->id, &r, 1.0f, n->focused ? (ZCSR_Color){0.30f,0.60f,0.90f,1.0f} : border_col, layer);
            if (n->focused) {
                if (sel_start != sel_end) {
                    ZCSR_Rect sel = { r.x + 8.0f + (float)sel_start * caret_advance,
                                      r.y + 4.0f,
                                      (float)(sel_end - sel_start) * caret_advance,
                                      r.height - 8.0f };
                    push_rect(ui, n->id, &sel, (ZCSR_Color){0.30f,0.60f,0.90f,0.35f}, layer + 1);
                }
                ZCSR_Rect caret = { r.x + 8.0f + (float)n->caret_byte * caret_advance,
                                    r.y + 4.0f, 2.0f, r.height - 8.0f };
                push_rect(ui, n->id, &caret, caret_col, layer + 1);
            }
            break;
        }

        /* ---- ScrollView: clip + bg + border ---- */
        case ZCSR_COMPONENT_SCROLL_VIEW: {
            push_clip_push(ui, n->id, &r, layer);
            push_rect(ui, n->id, &r, bg_color, layer);
            push_border(ui, n->id, &r, 1.0f, border_col, layer);
            /* Scrollbar thumb on right side */
            if (n->content_h > r.height) {
                float track_h = r.height;
                float thumb_h = track_h * (r.height / n->content_h);
                float max_scroll = n->content_h - r.height;
                float frac = max_scroll > 0 ? n->scroll_y / max_scroll : 0;
                ZCSR_Rect sb = { r.x + r.width - 8.0f, r.y + frac * (track_h - thumb_h), 6.0f, thumb_h };
                push_rect(ui, n->id, &sb, knob_col, layer + 1);
            }
            push_clip_pop(ui, n->id, layer);
            break;
        }

        default:
            break;
        }
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_draw_command_count(const ZCSR_UI* ui, uint32_t* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    *out = ui->draw_count;
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_draw_command(const ZCSR_UI* ui, uint32_t idx, ZCSR_DrawCommand* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    if (idx >= ui->draw_count) return ZCSR_ERR_NOT_FOUND;
    *out = ui->draw_cmds[idx];
    return ZCSR_OK;
}

/* ---- Style colors ---- */
ZCSR_Result zcsr_node_set_color(ZCSR_UI* ui, ZCSR_NodeId id,
                                ZCSR_ColorRole role, ZCSR_Color color)
{
    ZCSR_UI_Node* n = ui_find_node(ui, id);
    if (!n) return ZCSR_ERR_NOT_FOUND;
    switch (role) {
    case ZCSR_COLOR_BG:     n->bg_color = color;    n->bg_override = true;    break;
    case ZCSR_COLOR_TEXT:   n->text_color = color;  n->text_override = true;  break;
    case ZCSR_COLOR_BORDER: n->border_color = color; n->border_override = true; break;
    default: return ZCSR_ERR_INVALID_ARGUMENT;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_node_get_color(const ZCSR_UI* ui, ZCSR_NodeId id,
                                ZCSR_ColorRole role, ZCSR_Color* out)
{
    const ZCSR_UI_Node* n = ui_find_node_c(ui, id);
    if (!n || !out) return ZCSR_ERR_NOT_FOUND;
    switch (role) {
    case ZCSR_COLOR_BG:     *out = n->bg_color; break;
    case ZCSR_COLOR_TEXT:   *out = n->text_color; break;
    case ZCSR_COLOR_BORDER: *out = n->border_color; break;
    default: return ZCSR_ERR_INVALID_ARGUMENT;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_dropped_events(const ZCSR_UI* ui, uint32_t* out_count)
{
    if (!ui || !out_count) return ZCSR_ERR_NULL_POINTER;
    *out_count = ui->dropped_events;
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_dropped_draw(const ZCSR_UI* ui, uint32_t* out_count)
{
    if (!ui || !out_count) return ZCSR_ERR_NULL_POINTER;
    *out_count = ui->dropped_draw;
    return ZCSR_OK;
}
