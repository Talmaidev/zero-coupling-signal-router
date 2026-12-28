/* modules/ui/ui.c — ZCSR UI neutral base.
 *
 * The engine base owns only the fixed instance pool, the neutral node tree,
 * geometry, colors, focus identity and the geometry draw list. Interaction
 * (hover / pressed / popup, input pumping, pointer capture, event dispatch,
 * widget product state and editing) is owned by the UIM Runtime; this layer
 * keeps no interaction state machine and no input/event queue.
 *
 * The neutral draw list emits geometry primitives only. Panel / Label /
 * Separator / Image remain neutral primitives; Button / Toggle / Slider /
 * Dropdown / TextInput / ScrollView node identities are retained for stable
 * mapping, but their former widget visuals are no longer emitted here.
 */
#include "ui_internal.h"
#include "zcsr/diagnostics.h"

static ZCSR_UI g_ui_pool[ZCSR_UI_MAX_INSTANCE_COUNT];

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
 * func_id fails closed at node creation. */
#define UI_COMPONENT_FUNCS(X) \
    X(ZCSR_COMPONENT_PANEL)       \
    X(ZCSR_COMPONENT_BUTTON)      \
    X(ZCSR_COMPONENT_TOGGLE)      \
    X(ZCSR_COMPONENT_SLIDER)      \
    X(ZCSR_COMPONENT_DROPDOWN)    \
    X(ZCSR_COMPONENT_LABEL)       \
    X(ZCSR_COMPONENT_SEPARATOR)   \
    X(ZCSR_COMPONENT_IMAGE)       \
    X(ZCSR_COMPONENT_TEXT_INPUT)  \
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
    n->parent = parent_id;

    /* Default style colors. */
    n->bg_color     = (ZCSR_Color){0.12f, 0.14f, 0.17f, 1.0f};
    n->text_color   = (ZCSR_Color){0.85f, 0.87f, 0.90f, 1.0f};
    n->border_color = (ZCSR_Color){0.25f, 0.28f, 0.33f, 1.0f};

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
         * not need release. */
        n->text_buf[0] = '\0';
        n->text_bytes = 0;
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

/* Focus identity only: the UIM Runtime owns focus behavior. The base records
 * which node id holds the focus slot; it does not drive any visual or editing
 * state from it. */
ZCSR_Result zcsr_ui_set_focus(ZCSR_UI* ui, ZCSR_NodeId id)
{
    if (!ui) return ZCSR_ERR_NULL_POINTER;
    if (id != ZCSR_NODE_INVALID && !ui_find_node(ui, id)) return ZCSR_ERR_NOT_FOUND;
    ui->focus_id = id;
    return ZCSR_OK;
}

ZCSR_Result zcsr_ui_get_focus(const ZCSR_UI* ui, ZCSR_NodeId* out)
{
    if (!ui || !out) return ZCSR_ERR_NULL_POINTER;
    *out = ui->focus_id;
    return ZCSR_OK;
}

/* ---- Text writer shared by the neutral primitive setters. ---- */
ZCSR_Result ui_node_write_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) {
        ZCSR_LOG_ERROR("ui_node", "set_text: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }
    if (!t && n > 0u) {
        ZCSR_LOG_ERROR("ui_node", "set_text: NULL text with non-zero length");
        return ZCSR_ERR_INVALID_ARGUMENT;
    }
    if (n >= ZCSR_UI_TEXT_CAPACITY) {
        ZCSR_LOG_ERROR("ui_node", "set_text: text too long: %u >= %u", n, ZCSR_UI_TEXT_CAPACITY);
        return ZCSR_ERR_BUFFER_TOO_SMALL;
    }

    if (n > 0u && t) memcpy(nd->text_buf, t, n);
    nd->text_buf[n] = '\0';
    nd->text_bytes = n;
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

/* ---- Style helpers: caller overrides must survive any state changes. ---- */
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
    uint32_t i, k, node_count;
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
        uint32_t j = i;
        while (j > 0 && ui->nodes[draw_order[j - 1]].z_order > key_layer) {
            draw_order[j] = draw_order[j - 1];
            j--;
        }
        draw_order[j] = key;
    }

    static const ZCSR_Color bg_color  = {0.12f, 0.14f, 0.17f, 1.0f};

    for (k = 0; k < node_count; k++) {
        ZCSR_UI_Node* n = &ui->nodes[draw_order[k]];
        if ((n->flags & ZCSR_NODE_VISIBLE) == 0) continue;
        ZCSR_Rect r;
        int32_t layer = n->z_order;
        if (zcsr_node_get_world_rect(ui, n->id, &r) != ZCSR_OK) continue;

        switch (n->component) {
        /* ---- Panel: solid background + border ---- */
        case ZCSR_COMPONENT_PANEL:
            push_rect(ui, n->id, &r, ui_bg_color(n, bg_color), layer);
            push_border(ui, n->id, &r, 1.0f, ui_border_color(n), layer);
            break;

        /* ---- Label: text only, no bg/border ---- */
        case ZCSR_COMPONENT_LABEL:
            if (n->text_bytes > 0u)
                push_text(ui, n->id, &r, n->text_buf, n->text_bytes, ui_text_color(n), layer);
            break;

        /* ---- Separator: thin line, derived from the rect aspect ---- */
        case ZCSR_COMPONENT_SEPARATOR: {
            ZCSR_Rect line;
            if (r.height > r.width) { /* vertical */
                line.x = r.x + r.width * 0.5f - 1.0f;
                line.y = r.y; line.width = 2.0f; line.height = r.height;
            } else { /* horizontal */
                line.x = r.x; line.y = r.y + r.height * 0.5f - 1.0f;
                line.width = r.width; line.height = 2.0f;
            }
            push_rect(ui, n->id, &line, ui_border_color(n), layer);
            break;
        }

        /* ---- Image: real texture command when a resource key exists;
         * otherwise draw the missing-image style. ---- */
        case ZCSR_COMPONENT_IMAGE: {
            if (n->resource_key != 0u) {
                /* When UV is unset, sample the whole image (1,1), avoiding 0,0
                 * that would make it fully transparent. */
                ZCSR_Rect uv;
                uv.x = n->uv_x;
                uv.y = n->uv_y;
                uv.width  = (n->uv_w > 0.0f) ? n->uv_w : 1.0f;
                uv.height = (n->uv_h > 0.0f) ? n->uv_h : 1.0f;
                push_image(ui, n->id, &r, n->resource_key, &uv, ui_bg_color(n, bg_color),
                           n->fit_mode, layer);
            } else {
                push_rect(ui, n->id, &r, (ZCSR_Color){0.08f,0.09f,0.11f,1.0f}, layer);
                push_border(ui, n->id, &r, 1.0f, ui_border_color(n), layer);
            }
            break;
        }

        /* Retired widget identities: Button / Toggle / Slider / Dropdown /
         * TextInput / ScrollView keep their stable component IDs, but the
         * engine base no longer emits widget interaction visuals; the UIM
         * Runtime owns those. */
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

ZCSR_Result zcsr_ui_get_dropped_draw(const ZCSR_UI* ui, uint32_t* out_count)
{
    if (!ui || !out_count) return ZCSR_ERR_NULL_POINTER;
    *out_count = ui->dropped_draw;
    return ZCSR_OK;
}
