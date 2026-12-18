#include "rpc.h"
#include "cJSON.h"
#include "config.h"
#include "snippets.h"
#include "transport.h"
#include "visitor.h"
#include "workspace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Workspace ws;
static MlangConfig cfg;
static bool client_supports_snippets = true;

static void send_json(cJSON *root) {
    char *serialized = cJSON_PrintUnformatted(root);
    if (serialized) {
        transport_send_message(serialized);
        free(serialized);
    }
    cJSON_Delete(root);
}

static cJSON *make_response(const cJSON *id, cJSON *result) {
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddStringToObject(resp, "jsonrpc", "2.0");
    if (id) {
        cJSON_AddItemToObject(resp, "id", cJSON_Duplicate(id, 1));
    } else {
        cJSON_AddNullToObject(resp, "id");
    }
    cJSON_AddItemToObject(resp, "result", result ? result : cJSON_CreateNull());
    return resp;
}

static cJSON *make_range(size_t line, size_t col, size_t end_line, size_t end_col) {
    cJSON *range = cJSON_CreateObject();
    cJSON *start = cJSON_CreateObject();
    cJSON *end = cJSON_CreateObject();
    cJSON_AddNumberToObject(start, "line", (double)line);
    cJSON_AddNumberToObject(start, "character", (double)col);
    cJSON_AddNumberToObject(end, "line", (double)end_line);
    cJSON_AddNumberToObject(end, "character", (double)end_col);
    cJSON_AddItemToObject(range, "start", start);
    cJSON_AddItemToObject(range, "end", end);
    return range;
}

static void publish_diagnostics(const WorkspaceOpenDoc *doc) {
    cJSON *notif = cJSON_CreateObject();
    cJSON *params = cJSON_CreateObject();
    cJSON *diags_arr = cJSON_CreateArray();

    cJSON_AddStringToObject(notif, "jsonrpc", "2.0");
    cJSON_AddStringToObject(notif, "method", "textDocument/publishDiagnostics");
    cJSON_AddStringToObject(params, "uri", doc->uri);

    if (doc->has_analysis) {
        for (size_t i = 0; i < doc->analysis.diagnostic_count; i++) {
            const Diagnostic *d = &doc->analysis.diagnostics[i];
            cJSON *item = cJSON_CreateObject();
            cJSON_AddItemToObject(item, "range", make_range(d->line, d->column, d->end_line, d->end_column));
            cJSON_AddNumberToObject(item, "severity", (double)d->severity);
            cJSON_AddStringToObject(item, "source", "mlang");
            cJSON_AddStringToObject(item, "message", d->message);
            cJSON_AddItemToArray(diags_arr, item);
        }
    }

    cJSON_AddItemToObject(params, "diagnostics", diags_arr);
    cJSON_AddItemToObject(notif, "params", params);
    send_json(notif);
}

static void apply_mlang_options(const cJSON *opts) {
  if (!cJSON_IsObject(opts)) return;

  const cJSON *dialect = cJSON_GetObjectItemCaseSensitive(opts, "dialect");
  if (cJSON_IsString(dialect)) {
    config_set_dialect(&cfg, dialect->valuestring);
    workspace_set_dialect(&ws, cfg.dialect);
  }

  const cJSON *def_path = cJSON_GetObjectItemCaseSensitive(opts, "defaultPath");
  if (cJSON_IsString(def_path)) {
    config_set_default_path(&cfg, def_path->valuestring);
    if (!ws.root_dir && cfg.default_path) {
      workspace_set_root_path(&ws, cfg.default_path);
    }
  }
}

static void handle_initialize(const cJSON *id, const cJSON *params) {
    client_supports_snippets = true;

    if (cJSON_IsObject(params)) {
        const cJSON *folders = cJSON_GetObjectItemCaseSensitive(params, "workspaceFolders");
        const cJSON *root_uri = cJSON_GetObjectItemCaseSensitive(params, "rootUri");
        const cJSON *root_path = cJSON_GetObjectItemCaseSensitive(params, "rootPath");

        if (cJSON_IsArray(folders) && cJSON_GetArraySize(folders) > 0) {
            const cJSON *first = cJSON_GetArrayItem(folders, 0);
            const cJSON *folder_uri = cJSON_GetObjectItemCaseSensitive(first, "uri");
            if (cJSON_IsString(folder_uri)) {
                workspace_set_root_uri(&ws, folder_uri->valuestring);
            }
        } else if (cJSON_IsString(root_uri)) {
            workspace_set_root_uri(&ws, root_uri->valuestring);
        } else if (cJSON_IsString(root_path)) {
            workspace_set_root_path(&ws, root_path->valuestring);
        }

        const cJSON *init_opts = cJSON_GetObjectItemCaseSensitive(params, "initializationOptions");
        apply_mlang_options(init_opts);

        const cJSON *caps_in = cJSON_GetObjectItemCaseSensitive(params, "capabilities");
        const cJSON *td = cJSON_GetObjectItemCaseSensitive(caps_in, "textDocument");
        const cJSON *comp = cJSON_GetObjectItemCaseSensitive(td, "completion");
        const cJSON *comp_item = cJSON_GetObjectItemCaseSensitive(comp, "completionItem");
        const cJSON *snip = cJSON_GetObjectItemCaseSensitive(comp_item, "snippetSupport");
        if (cJSON_IsBool(snip)) {
            client_supports_snippets = cJSON_IsTrue(snip);
        }
    }

    cJSON *result = cJSON_CreateObject();
    cJSON *caps = cJSON_CreateObject();
    cJSON *comp_opts = cJSON_CreateObject();
    cJSON *info = cJSON_CreateObject();

    cJSON_AddNumberToObject(caps, "textDocumentSync", 1);
    cJSON_AddBoolToObject(caps, "documentSymbolProvider", 1);
    cJSON_AddBoolToObject(caps, "definitionProvider", 1);
    cJSON_AddBoolToObject(caps, "referencesProvider", 1);
    cJSON_AddBoolToObject(caps, "hoverProvider", 1);

    cJSON_AddBoolToObject(comp_opts, "resolveProvider", 0);
    cJSON_AddItemToObject(caps, "completionProvider", comp_opts);

    cJSON_AddStringToObject(info, "name", "mlang");
    cJSON_AddStringToObject(info, "version", "0.1.0");

    cJSON_AddItemToObject(result, "capabilities", caps);
    cJSON_AddItemToObject(result, "serverInfo", info);
    send_json(make_response(id, result));
}

static void handle_did_change_configuration(const cJSON *params) {
    if (!cJSON_IsObject(params)) return;
    const cJSON *settings = cJSON_GetObjectItemCaseSensitive(params, "settings");
    const cJSON *mlang = cJSON_GetObjectItemCaseSensitive(settings, "mlang");
    apply_mlang_options(mlang);
}

static void handle_did_open(const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(td, "text");
    if (cJSON_IsString(uri) && cJSON_IsString(text)) {
        WorkspaceOpenDoc *doc = workspace_upsert_doc(&ws, uri->valuestring, text->valuestring);
        if (doc) publish_diagnostics(doc);
    }
}

static void handle_did_change(const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *changes = cJSON_GetObjectItemCaseSensitive(params, "contentChanges");
    if (!cJSON_IsString(uri) || !cJSON_IsArray(changes)) return;

    int count = cJSON_GetArraySize(changes);
    if (count > 0) {
        const cJSON *last = cJSON_GetArrayItem(changes, count - 1);
        const cJSON *text = cJSON_GetObjectItemCaseSensitive(last, "text");
        if (cJSON_IsString(text)) {
            WorkspaceOpenDoc *doc = workspace_upsert_doc(&ws, uri->valuestring, text->valuestring);
            if (doc) publish_diagnostics(doc);
        }
    }
}

static void handle_did_close(const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    if (cJSON_IsString(uri)) {
        workspace_remove_doc(&ws, uri->valuestring);
    }
}

static void handle_document_symbol(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    WorkspaceOpenDoc *doc = cJSON_IsString(uri) ? workspace_find_doc(&ws, uri->valuestring) : NULL;

    cJSON *arr = cJSON_CreateArray();
    if (doc && doc->has_analysis) {
        for (size_t i = 0; i < doc->analysis.symbol_count; i++) {
            const Symbol *sym = &doc->analysis.symbols[i];
            if (sym->kind != SYMBOL_FUNCTION && sym->scope_id != 0) continue;

            cJSON *item = cJSON_CreateObject();
            cJSON_AddStringToObject(item, "name", sym->name);
            cJSON_AddStringToObject(item, "detail", sym->detail);
            cJSON_AddNumberToObject(item, "kind", sym->kind == SYMBOL_FUNCTION ? 12 : 13);

            cJSON *range = make_range(sym->line, sym->column, sym->end_line, sym->end_column);
            cJSON *sel_range = make_range(sym->line, sym->column, sym->line, sym->column + strlen(sym->name));
            cJSON_AddItemToObject(item, "range", range);
            cJSON_AddItemToObject(item, "selectionRange", sel_range);
            cJSON_AddItemToArray(arr, item);
        }
    }
    send_json(make_response(id, arr));
}

static void handle_definition(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");

    if (!cJSON_IsString(uri) || !cJSON_IsNumber(line) || !cJSON_IsNumber(character) ||
        line->valueint < 0 || character->valueint < 0) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    WorkspaceLocation def_loc;
    if (!workspace_find_definition(&ws, uri->valuestring, (size_t)line->valueint,
                                   (size_t)character->valueint, &def_loc)) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    cJSON *loc = cJSON_CreateObject();
    cJSON_AddStringToObject(loc, "uri", def_loc.uri);
    cJSON_AddItemToObject(loc, "range", make_range(def_loc.line, def_loc.column,
                                                   def_loc.end_line, def_loc.end_column));
    workspace_free_location(&def_loc);
    send_json(make_response(id, loc));
}

static void handle_references(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");
    const cJSON *context = cJSON_GetObjectItemCaseSensitive(params, "context");
    const cJSON *inc_decl_item = cJSON_GetObjectItemCaseSensitive(context, "includeDeclaration");

    cJSON *arr = cJSON_CreateArray();
    if (!cJSON_IsString(uri) || !cJSON_IsNumber(line) || !cJSON_IsNumber(character) ||
        line->valueint < 0 || character->valueint < 0) {
        send_json(make_response(id, arr));
        return;
    }

    bool include_declaration = cJSON_IsBool(inc_decl_item) ? cJSON_IsTrue(inc_decl_item) : true;
    WorkspaceLocationList locs;
    workspace_find_references(
        &ws,
        uri->valuestring,
        (size_t)line->valueint,
        (size_t)character->valueint,
        include_declaration,
        &locs
    );

    for (size_t i = 0; i < locs.count; i++) {
        const WorkspaceLocation *r = &locs.items[i];
        cJSON *loc = cJSON_CreateObject();
        cJSON_AddStringToObject(loc, "uri", r->uri);
        cJSON_AddItemToObject(loc, "range", make_range(r->line, r->column, r->end_line, r->end_column));
        cJSON_AddItemToArray(arr, loc);
    }

    workspace_free_locations(&locs);
    send_json(make_response(id, arr));
}

static void handle_hover(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");

    if (!cJSON_IsString(uri) || !cJSON_IsNumber(line) || !cJSON_IsNumber(character) ||
        line->valueint < 0 || character->valueint < 0) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    WorkspaceLocation def_loc;
    if (!workspace_find_definition(&ws, uri->valuestring, (size_t)line->valueint,
                                   (size_t)character->valueint, &def_loc)) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    char *md = visitor_format_markdown(def_loc.detail, def_loc.doc);
    workspace_free_location(&def_loc);

    cJSON *hover = cJSON_CreateObject();
    cJSON *contents = cJSON_CreateObject();
    cJSON_AddStringToObject(contents, "kind", "markdown");
    cJSON_AddStringToObject(contents, "value", md ? md : "");
    cJSON_AddItemToObject(hover, "contents", contents);
    free(md);
    send_json(make_response(id, hover));
}

static void handle_completion(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");

    const char *uri_str = cJSON_IsString(uri) ? uri->valuestring : NULL;
    size_t req_line = (cJSON_IsNumber(line) && line->valueint >= 0) ? (size_t)line->valueint : 0;
    size_t req_col = (cJSON_IsNumber(character) && character->valueint >= 0) ? (size_t)character->valueint : 0;

    CompletionList list;
    workspace_get_completions(&ws, uri_str, req_line, req_col, &list);

    cJSON *arr = cJSON_CreateArray();
    for (size_t i = 0; i < list.count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "label", list.items[i].label);
        cJSON_AddStringToObject(item, "detail", list.items[i].detail);
        cJSON_AddNumberToObject(item, "kind", (double)list.items[i].kind);

        if (list.items[i].documentation) {
            cJSON *doc_obj = cJSON_CreateObject();
            cJSON_AddStringToObject(doc_obj, "kind", "markdown");
            cJSON_AddStringToObject(doc_obj, "value", list.items[i].documentation);
            cJSON_AddItemToObject(item, "documentation", doc_obj);
        }

        cJSON_AddItemToArray(arr, item);
    }

    visitor_free_completions(&list);

    if (client_supports_snippets) {
        const WorkspaceOpenDoc *doc = workspace_find_doc(&ws, uri_str);
        snippets_append_to_json(arr, doc ? doc->text : "", req_line, req_col);
    }

    send_json(make_response(id, arr));
}

void rpc_init(void) {
    client_supports_snippets = true;
    config_init(&cfg);
    workspace_init(&ws);
}

bool rpc_handle_message(const char *raw_json) {
    cJSON *root = cJSON_Parse(raw_json);
    if (!root) return true;

    const cJSON *method_item = cJSON_GetObjectItemCaseSensitive(root, "method");
    const cJSON *id_item = cJSON_GetObjectItemCaseSensitive(root, "id");
    const cJSON *params_item = cJSON_GetObjectItemCaseSensitive(root, "params");

    if (!cJSON_IsString(method_item)) {
        cJSON_Delete(root);
        return true;
    }

    const char *method = method_item->valuestring;
    bool keep_running = true;

    if (strcmp(method, "initialize") == 0) {
        handle_initialize(id_item, params_item);
    } else if (strcmp(method, "shutdown") == 0) {
        send_json(make_response(id_item, cJSON_CreateNull()));
    } else if (strcmp(method, "exit") == 0) {
        keep_running = false;
    } else if (strcmp(method, "workspace/didChangeConfiguration") == 0) {
        handle_did_change_configuration(params_item);
    } else if (strcmp(method, "textDocument/didOpen") == 0) {
        handle_did_open(params_item);
    } else if (strcmp(method, "textDocument/didChange") == 0) {
        handle_did_change(params_item);
    } else if (strcmp(method, "textDocument/didClose") == 0) {
        handle_did_close(params_item);
    } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
        handle_document_symbol(id_item, params_item);
    } else if (strcmp(method, "textDocument/definition") == 0) {
        handle_definition(id_item, params_item);
    } else if (strcmp(method, "textDocument/references") == 0) {
        handle_references(id_item, params_item);
    } else if (strcmp(method, "textDocument/hover") == 0) {
        handle_hover(id_item, params_item);
    } else if (strcmp(method, "textDocument/completion") == 0) {
        handle_completion(id_item, params_item);
    } else if (id_item) {
        send_json(make_response(id_item, cJSON_CreateNull()));
    }

    cJSON_Delete(root);
    return keep_running;
}

void rpc_shutdown(void) {
    config_free(&cfg);
    workspace_free(&ws);
}
