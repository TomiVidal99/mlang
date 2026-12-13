#include "rpc.h"
#include "cJSON.h"
#include "parser.h"
#include "transport.h"
#include "visitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *uri;
    char *text;
    AnalysisResult analysis;
    bool has_analysis;
} Document;

static Document *docs = NULL;
static size_t doc_count = 0;
static size_t doc_capacity = 0;

static char *str_dup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static Document *find_doc(const char *uri) {
    if (!uri) return NULL;
    for (size_t i = 0; i < doc_count; i++) {
        if (strcmp(docs[i].uri, uri) == 0) {
            return &docs[i];
        }
    }
    return NULL;
}

static Document *upsert_doc(const char *uri, const char *text) {
    Document *doc = find_doc(uri);
    if (!doc) {
        if (doc_count >= doc_capacity) {
            size_t new_cap = doc_capacity == 0 ? 8 : doc_capacity * 2;
            Document *new_docs = realloc(docs, new_cap * sizeof(Document));
            if (!new_docs) return NULL;
            docs = new_docs;
            doc_capacity = new_cap;
        }
        doc = &docs[doc_count++];
        memset(doc, 0, sizeof(Document));
        doc->uri = str_dup(uri);
    }

    free(doc->text);
    doc->text = str_dup(text);

    if (doc->has_analysis) {
        visitor_free(&doc->analysis);
        doc->has_analysis = false;
    }

    Parser p;
    parser_init(&p, doc->text);
    ASTNode *ast = parser_parse(&p);
    visitor_analyze(&doc->analysis, &p, ast);
    doc->has_analysis = true;

    ast_free(ast);
    parser_free(&p);
    return doc;
}

static void remove_doc(const char *uri) {
    if (!uri) return;
    for (size_t i = 0; i < doc_count; i++) {
        if (strcmp(docs[i].uri, uri) == 0) {
            free(docs[i].uri);
            free(docs[i].text);
            if (docs[i].has_analysis) {
                visitor_free(&docs[i].analysis);
            }
            docs[i] = docs[doc_count - 1];
            doc_count--;
            return;
        }
    }
}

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

static void publish_diagnostics(const Document *doc) {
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

static void handle_initialize(const cJSON *id) {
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

static void handle_did_open(const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(td, "text");
    if (cJSON_IsString(uri) && cJSON_IsString(text)) {
        Document *doc = upsert_doc(uri->valuestring, text->valuestring);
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
            Document *doc = upsert_doc(uri->valuestring, text->valuestring);
            if (doc) publish_diagnostics(doc);
        }
    }
}

static void handle_did_close(const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    if (cJSON_IsString(uri)) {
        remove_doc(uri->valuestring);
    }
}

static void handle_document_symbol(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    Document *doc = cJSON_IsString(uri) ? find_doc(uri->valuestring) : NULL;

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

    Document *doc = cJSON_IsString(uri) ? find_doc(uri->valuestring) : NULL;
    if (!doc || !doc->has_analysis || !cJSON_IsNumber(line) || !cJSON_IsNumber(character)) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    const Symbol *def = visitor_find_definition(&doc->analysis, (size_t)line->valueint, (size_t)character->valueint);
    if (!def) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    cJSON *loc = cJSON_CreateObject();
    cJSON_AddStringToObject(loc, "uri", doc->uri);
    cJSON_AddItemToObject(loc, "range", make_range(def->line, def->column, def->line, def->column + strlen(def->name)));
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

    Document *doc = cJSON_IsString(uri) ? find_doc(uri->valuestring) : NULL;
    cJSON *arr = cJSON_CreateArray();

    if (!doc || !doc->has_analysis || !cJSON_IsNumber(line) || !cJSON_IsNumber(character)) {
        send_json(make_response(id, arr));
        return;
    }

    bool include_declaration = cJSON_IsBool(inc_decl_item) ? cJSON_IsTrue(inc_decl_item) : true;
    ReferenceList refs;
    visitor_find_references(
        &doc->analysis,
        (size_t)line->valueint,
        (size_t)character->valueint,
        include_declaration,
        &refs
    );

    for (size_t i = 0; i < refs.count; i++) {
        const SymbolRef *r = &refs.items[i];
        cJSON *loc = cJSON_CreateObject();
        cJSON_AddStringToObject(loc, "uri", doc->uri);
        cJSON_AddItemToObject(loc, "range", make_range(r->line, r->column, r->line, r->column + r->length));
        cJSON_AddItemToArray(arr, loc);
    }

    visitor_free_references(&refs);
    send_json(make_response(id, arr));
}

static void handle_hover(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");

    Document *doc = cJSON_IsString(uri) ? find_doc(uri->valuestring) : NULL;
    if (!doc || !doc->has_analysis || !cJSON_IsNumber(line) || !cJSON_IsNumber(character)) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    const Symbol *def = visitor_find_definition(&doc->analysis, (size_t)line->valueint, (size_t)character->valueint);
    if (!def) {
        send_json(make_response(id, cJSON_CreateNull()));
        return;
    }

    char md[640];
    snprintf(md, sizeof(md), "```matlab\n%s\n```", def->detail[0] ? def->detail : def->name);

    cJSON *hover = cJSON_CreateObject();
    cJSON *contents = cJSON_CreateObject();
    cJSON_AddStringToObject(contents, "kind", "markdown");
    cJSON_AddStringToObject(contents, "value", md);
    cJSON_AddItemToObject(hover, "contents", contents);
    send_json(make_response(id, hover));
}

static void handle_completion(const cJSON *id, const cJSON *params) {
    const cJSON *td = cJSON_GetObjectItemCaseSensitive(params, "textDocument");
    const cJSON *uri = cJSON_GetObjectItemCaseSensitive(td, "uri");
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(params, "position");
    const cJSON *line = cJSON_GetObjectItemCaseSensitive(pos, "line");
    const cJSON *character = cJSON_GetObjectItemCaseSensitive(pos, "character");

    Document *doc = cJSON_IsString(uri) ? find_doc(uri->valuestring) : NULL;
    size_t req_line = cJSON_IsNumber(line) ? (size_t)line->valueint : 0;
    size_t req_col = cJSON_IsNumber(character) ? (size_t)character->valueint : 0;

    CompletionList list;
    visitor_get_completions(
        (doc && doc->has_analysis) ? &doc->analysis : NULL,
        doc ? doc->text : "",
        req_line,
        req_col,
        &list
    );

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
    send_json(make_response(id, arr));
}

void rpc_init(void) {
    docs = NULL;
    doc_count = 0;
    doc_capacity = 0;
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
        handle_initialize(id_item);
    } else if (strcmp(method, "shutdown") == 0) {
        send_json(make_response(id_item, cJSON_CreateNull()));
    } else if (strcmp(method, "exit") == 0) {
        keep_running = false;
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
    for (size_t i = 0; i < doc_count; i++) {
        free(docs[i].uri);
        free(docs[i].text);
        if (docs[i].has_analysis) {
            visitor_free(&docs[i].analysis);
        }
    }
    free(docs);
    docs = NULL;
    doc_count = 0;
    doc_capacity = 0;
}
