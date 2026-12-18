#ifndef WORKSPACE_H
#define WORKSPACE_H

#include "config.h"
#include "parser.h"
#include "visitor.h"
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

typedef struct {
    char *path;
    bool recursive;
} WorkspaceAddpath;

typedef struct {
    char *uri;
    char *path;
    char *dir;
    char *text;
    AnalysisResult analysis;
    bool has_analysis;
    WorkspaceAddpath *addpaths;
    size_t addpath_count;
} WorkspaceOpenDoc;

typedef struct {
    char *uri;
    char *path;
    char *dir;
    char *text;
    AnalysisResult analysis;
    WorkspaceAddpath *addpaths;
    size_t addpath_count;
    time_t mtime_sec;
    long mtime_nsec;
    off_t size;
} WorkspaceCachedFile;

typedef struct {
    char *uri;
    size_t line;
    size_t column;
    size_t end_line;
    size_t end_column;
    char *detail;
    char *doc;
} WorkspaceLocation;

typedef struct {
    WorkspaceLocation *items;
    size_t count;
    size_t capacity;
} WorkspaceLocationList;

typedef struct {
    char *root_dir;
    MlangDialect dialect;
    WorkspaceOpenDoc *open_docs;
    size_t open_count;
    size_t open_capacity;
    WorkspaceCachedFile *cache;
    size_t cache_count;
    size_t cache_capacity;
} Workspace;

void workspace_init(Workspace *ws);
void workspace_free(Workspace *ws);
void workspace_set_dialect(Workspace *ws, MlangDialect dialect);

void workspace_set_root_uri(Workspace *ws, const char *root_uri);
void workspace_set_root_path(Workspace *ws, const char *root_path);

WorkspaceOpenDoc *workspace_upsert_doc(Workspace *ws, const char *uri, const char *text);
WorkspaceOpenDoc *workspace_find_doc(Workspace *ws, const char *uri);
void workspace_remove_doc(Workspace *ws, const char *uri);

bool workspace_find_definition(Workspace *ws, const char *uri, size_t line, size_t column, WorkspaceLocation *out);
void workspace_find_references(Workspace *ws, const char *uri, size_t line, size_t column, bool include_declaration, WorkspaceLocationList *out);
void workspace_get_completions(Workspace *ws, const char *uri, size_t line, size_t column, CompletionList *out);
void workspace_free_location(WorkspaceLocation *loc);
void workspace_free_locations(WorkspaceLocationList *list);

bool workspace_uri_to_path(const char *uri, char *out, size_t out_cap);
bool workspace_path_to_uri(const char *path, char *out, size_t out_cap);

#endif
