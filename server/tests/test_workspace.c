#define _XOPEN_SOURCE 700

#include "workspace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ASSERT_TRUE(cond, msg)                                                 \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg));  \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static void write_text_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    ASSERT_TRUE(f != NULL, "Failed to create test file");
    fwrite(content, 1, strlen(content), f);
    fclose(f);
}

static void make_dir(const char *path) {
    ASSERT_TRUE(mkdir(path, 0755) == 0, "Failed to create test directory");
}

static void test_uri_path_roundtrip(void) {
    char path[1024];
    char uri[1024];

    ASSERT_TRUE(workspace_uri_to_path("file:///tmp/my%20ws/main.m", path, sizeof(path)),
                "Should decode file URI with space");
    ASSERT_TRUE(strcmp(path, "/tmp/my ws/main.m") == 0, "Decoded path mismatch");

    ASSERT_TRUE(workspace_path_to_uri("/tmp/my ws/main.m", uri, sizeof(uri)),
                "Should encode path with space");
    ASSERT_TRUE(strcmp(uri, "file:///tmp/my%20ws/main.m") == 0, "Encoded URI mismatch");
}

static void test_same_dir_definition_and_references(void) {
    char tmpl[] = "/tmp/mlang_ws_same_XXXXXX";
    char *ws_dir = mkdtemp(tmpl);
    ASSERT_TRUE(ws_dir != NULL, "mkdtemp failed");

    char helper_path[1024], caller2_path[1024], shadow_path[1024], main_path[1024];
    snprintf(helper_path, sizeof(helper_path), "%s/helper.m", ws_dir);
    snprintf(caller2_path, sizeof(caller2_path), "%s/caller2.m", ws_dir);
    snprintf(shadow_path, sizeof(shadow_path), "%s/shadow.m", ws_dir);
    snprintf(main_path, sizeof(main_path), "%s/main.m", ws_dir);

    write_text_file(helper_path,
                    "function y = helper(x)\n"
                    "  if x > 0\n"
                    "    y = helper(x - 1);\n"
                    "  else\n"
                    "    y = 0;\n"
                    "  end\n"
                    "end\n");
    write_text_file(caller2_path,
                    "function out = caller2(v)\n"
                    "  out = helper(v) + 1;\n"
                    "end\n");
    write_text_file(shadow_path,
                    "function out = shadow(helper)\n"
                    "  out = helper + 1;\n"
                    "end\n");
    const char *main_code =
        "function res = main(a)\n"
        "  res = helper(a);\n"
        "end\n";
    write_text_file(main_path, main_code);

    char main_uri[1024], helper_uri[1024], caller2_uri[1024];
    ASSERT_TRUE(workspace_path_to_uri(main_path, main_uri, sizeof(main_uri)), "main uri");
    ASSERT_TRUE(workspace_path_to_uri(helper_path, helper_uri, sizeof(helper_uri)), "helper uri");
    ASSERT_TRUE(workspace_path_to_uri(caller2_path, caller2_uri, sizeof(caller2_uri)), "caller2 uri");

    Workspace ws;
    workspace_init(&ws);
    ASSERT_TRUE(workspace_upsert_doc(&ws, main_uri, main_code) != NULL, "upsert main");

    WorkspaceLocation def;
    ASSERT_TRUE(workspace_find_definition(&ws, main_uri, 1, 9, &def),
                "Should find helper definition across files");
    ASSERT_TRUE(strcmp(def.uri, helper_uri) == 0, "Definition URI should be helper.m");
    ASSERT_TRUE(def.line == 0 && def.column == 13, "Definition should point to helper name");
    ASSERT_TRUE(strstr(def.detail, "function y = helper(x)") != NULL, "Detail should contain signature");
    workspace_free_location(&def);

    WorkspaceLocationList refs_all;
    workspace_find_references(&ws, main_uri, 1, 9, true, &refs_all);
    ASSERT_TRUE(refs_all.count == 4, "Expected 4 references (decl + recursive in helper.m, main.m, caller2.m)");
    workspace_free_locations(&refs_all);

    WorkspaceLocationList refs_usage;
    workspace_find_references(&ws, main_uri, 1, 9, false, &refs_usage);
    ASSERT_TRUE(refs_usage.count == 3, "Expected 3 usages excluding declaration");

    bool saw_helper_rec = false, saw_main = false, saw_caller2 = false;
    for (size_t i = 0; i < refs_usage.count; i++) {
        if (strcmp(refs_usage.items[i].uri, helper_uri) == 0 && refs_usage.items[i].line == 2) {
            saw_helper_rec = true;
        } else if (strcmp(refs_usage.items[i].uri, main_uri) == 0 && refs_usage.items[i].line == 1) {
            saw_main = true;
        } else if (strcmp(refs_usage.items[i].uri, caller2_uri) == 0 && refs_usage.items[i].line == 1) {
            saw_caller2 = true;
        }
    }
    ASSERT_TRUE(saw_helper_rec && saw_main && saw_caller2, "Missing expected cross-file reference");
    workspace_free_locations(&refs_usage);

    workspace_free(&ws);
    unlink(helper_path);
    unlink(caller2_path);
    unlink(shadow_path);
    unlink(main_path);
    rmdir(ws_dir);
}

static void test_addpath_and_unadded_subdirs(void) {
    char tmpl[] = "/tmp/mlang_ws_addpath_XXXXXX";
    char *ws_dir = mkdtemp(tmpl);
    ASSERT_TRUE(ws_dir != NULL, "mkdtemp failed");

    char added_dir[1024], nested_dir[1024], ignored_dir[1024], pkg_dir[1024], math_dir[1024];
    snprintf(added_dir, sizeof(added_dir), "%s/added_sub", ws_dir);
    snprintf(nested_dir, sizeof(nested_dir), "%s/added_sub/nested", ws_dir);
    snprintf(ignored_dir, sizeof(ignored_dir), "%s/ignored_sub", ws_dir);
    snprintf(pkg_dir, sizeof(pkg_dir), "%s/pkg", ws_dir);
    snprintf(math_dir, sizeof(math_dir), "%s/pkg/math", ws_dir);

    make_dir(added_dir);
    make_dir(nested_dir);
    make_dir(ignored_dir);
    make_dir(pkg_dir);
    make_dir(math_dir);

    char sub_fn[2048], nested_fn[2048], secret_fn[2048], math_fn[2048], main_path[2048];
    snprintf(sub_fn, sizeof(sub_fn), "%s/sub_fn.m", added_dir);
    snprintf(nested_fn, sizeof(nested_fn), "%s/nested_fn.m", nested_dir);
    snprintf(secret_fn, sizeof(secret_fn), "%s/secret_fn.m", ignored_dir);
    snprintf(math_fn, sizeof(math_fn), "%s/add_one.m", math_dir);
    snprintf(main_path, sizeof(main_path), "%s/main.m", ws_dir);

    write_text_file(sub_fn, "function y = sub_fn(x)\n  y = x + 1;\nend\n");
    write_text_file(nested_fn, "function y = nested_fn(x)\n  y = x + 2;\nend\n");
    write_text_file(secret_fn, "function y = secret_fn(x)\n  y = x + 3;\nend\n");
    write_text_file(math_fn, "function y = add_one(x)\n  y = x + 1;\nend\n");

    char main_uri[4096], sub_uri[4096], nested_uri[4096], math_uri[4096];
    ASSERT_TRUE(workspace_path_to_uri(main_path, main_uri, sizeof(main_uri)), "main uri");
    ASSERT_TRUE(workspace_path_to_uri(sub_fn, sub_uri, sizeof(sub_uri)), "sub uri");
    ASSERT_TRUE(workspace_path_to_uri(nested_fn, nested_uri, sizeof(nested_uri)), "nested uri");
    ASSERT_TRUE(workspace_path_to_uri(math_fn, math_uri, sizeof(math_uri)), "math uri");

    const char *code_v1 =
        "addpath('added_sub');\n"
        "addpath(fullfile('pkg', 'math'));\n"
        "% addpath('ignored_sub');\n"
        "a = sub_fn(1);\n"
        "b = nested_fn(2);\n"
        "c = secret_fn(3);\n"
        "d = add_one(4);\n";

    Workspace ws;
    workspace_init(&ws);
    ASSERT_TRUE(workspace_upsert_doc(&ws, main_uri, code_v1) != NULL, "upsert main v1");

    WorkspaceLocation def;
    ASSERT_TRUE(workspace_find_definition(&ws, main_uri, 3, 5, &def), "sub_fn should resolve via addpath");
    ASSERT_TRUE(strcmp(def.uri, sub_uri) == 0, "sub_fn URI mismatch");
    workspace_free_location(&def);

    ASSERT_TRUE(!workspace_find_definition(&ws, main_uri, 4, 5, &def),
                "nested_fn should NOT resolve without genpath");
    ASSERT_TRUE(!workspace_find_definition(&ws, main_uri, 5, 5, &def),
                "secret_fn in commented addpath should NOT resolve");

    ASSERT_TRUE(workspace_find_definition(&ws, main_uri, 6, 5, &def), "add_one should resolve via fullfile");
    ASSERT_TRUE(strcmp(def.uri, math_uri) == 0, "add_one URI mismatch");
    workspace_free_location(&def);

    const char *code_v2 =
        "addpath(genpath('added_sub'));\n"
        "a = sub_fn(1);\n"
        "b = nested_fn(2);\n"
        "c = secret_fn(3);\n";
    ASSERT_TRUE(workspace_upsert_doc(&ws, main_uri, code_v2) != NULL, "upsert main v2");

    ASSERT_TRUE(workspace_find_definition(&ws, main_uri, 2, 5, &def),
                "nested_fn should resolve with genpath");
    ASSERT_TRUE(strcmp(def.uri, nested_uri) == 0, "nested_fn URI mismatch");
    workspace_free_location(&def);

    ASSERT_TRUE(!workspace_find_definition(&ws, main_uri, 3, 5, &def),
                "secret_fn should still NOT resolve");

    workspace_free(&ws);
    unlink(sub_fn);
    unlink(nested_fn);
    unlink(secret_fn);
    unlink(math_fn);
    rmdir(math_dir);
    rmdir(pkg_dir);
    rmdir(ignored_dir);
    rmdir(nested_dir);
    rmdir(added_dir);
    rmdir(ws_dir);
}

static void test_in_memory_edits_override_disk(void) {
    char tmpl[] = "/tmp/mlang_ws_mem_XXXXXX";
    char *ws_dir = mkdtemp(tmpl);
    ASSERT_TRUE(ws_dir != NULL, "mkdtemp failed");

    char main_path[1024], helper_path[1024];
    snprintf(main_path, sizeof(main_path), "%s/main.m", ws_dir);
    snprintf(helper_path, sizeof(helper_path), "%s/helper.m", ws_dir);

    write_text_file(helper_path, "function y = helper(x)\n  y = x;\nend\n");
    write_text_file(main_path, "y = helper(1);\n");

    char main_uri[1024], helper_uri[1024];
    ASSERT_TRUE(workspace_path_to_uri(main_path, main_uri, sizeof(main_uri)), "main uri");
    ASSERT_TRUE(workspace_path_to_uri(helper_path, helper_uri, sizeof(helper_uri)), "helper uri");

    Workspace ws;
    workspace_init(&ws);
    workspace_upsert_doc(&ws, main_uri, "y = helper(1);\n");
    workspace_upsert_doc(&ws, helper_uri, "% edited\n\nfunction y = helper(x)\n  y = x + 10;\nend\n");

    WorkspaceLocation def;
    ASSERT_TRUE(workspace_find_definition(&ws, main_uri, 0, 5, &def), "Should find edited helper");
    ASSERT_TRUE(strcmp(def.uri, helper_uri) == 0, "Should point to helper.m");
    ASSERT_TRUE(def.line == 2, "Should reflect in-memory line 2 instead of disk line 0");
    workspace_free_location(&def);

    workspace_free(&ws);
    unlink(helper_path);
    unlink(main_path);
    rmdir(ws_dir);
}

static bool completion_has_label(const CompletionList *list, const char *label) {
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].label, label) == 0) {
            return true;
        }
    }
    return false;
}

static const CompletionItem *completion_find(const CompletionList *list, const char *label) {
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].label, label) == 0) {
            return &list->items[i];
        }
    }
    return NULL;
}

static void test_cross_file_completions(void) {
    char tmpl[] = "/tmp/mlang_ws_comp_XXXXXX";
    char *ws_dir = mkdtemp(tmpl);
    ASSERT_TRUE(ws_dir != NULL, "mkdtemp failed");

    char added_dir[1024], ignored_dir[1024];
    snprintf(added_dir, sizeof(added_dir), "%s/added_sub", ws_dir);
    snprintf(ignored_dir, sizeof(ignored_dir), "%s/ignored_sub", ws_dir);
    make_dir(added_dir);
    make_dir(ignored_dir);

    char helper_path[2048], sub_path[2048], hidden_path[2048], main_path[2048];
    snprintf(helper_path, sizeof(helper_path), "%s/helper_calc.m", ws_dir);
    snprintf(sub_path, sizeof(sub_path), "%s/sub_helper.m", added_dir);
    snprintf(hidden_path, sizeof(hidden_path), "%s/hidden_helper.m", ignored_dir);
    snprintf(main_path, sizeof(main_path), "%s/main.m", ws_dir);

    write_text_file(helper_path,
                    "% Multiplies x by two.\n"
                    "function y = helper_calc(x)\n"
                    "  local_secret = x * 2;\n"
                    "  y = local_secret;\n"
                    "end\n");
    write_text_file(sub_path,
                    "function y = sub_helper(a)\n"
                    "% SUB_HELPER Adds one to input.\n"
                    "  y = a + 1;\n"
                    "end\n");
    write_text_file(hidden_path,
                    "function y = hidden_helper(a)\n"
                    "  y = a;\n"
                    "end\n");

    const char *main_code =
        "addpath('added_sub');\n"
        "function out = main(v)\n"
        "  out = hel\n"
        "  x = \n"
        "end\n";

    char main_uri[4096];
    ASSERT_TRUE(workspace_path_to_uri(main_path, main_uri, sizeof(main_uri)), "main uri");

    Workspace ws;
    workspace_init(&ws);
    ASSERT_TRUE(workspace_upsert_doc(&ws, main_uri, main_code) != NULL, "upsert main");

    CompletionList prefix_list;
    workspace_get_completions(&ws, main_uri, 2, 11, &prefix_list);
    const CompletionItem *helper_item = completion_find(&prefix_list, "helper_calc");
    ASSERT_TRUE(helper_item != NULL, "Expected helper_calc in prefix completion");
    ASSERT_TRUE(helper_item->kind == COMPLETION_FUNCTION, "helper_calc should be COMPLETION_FUNCTION");
    ASSERT_TRUE(strcmp(helper_item->detail, "function y = helper_calc(x)") == 0, "helper_calc detail mismatch");
    ASSERT_TRUE(helper_item->documentation != NULL &&
                strstr(helper_item->documentation, "function y = helper_calc(x)") != NULL &&
                strstr(helper_item->documentation, "Multiplies x by two.") != NULL,
                "helper_calc documentation mismatch");
    ASSERT_TRUE(!completion_has_label(&prefix_list, "sub_helper"), "sub_helper should be filtered out by prefix 'hel'");
    ASSERT_TRUE(!completion_has_label(&prefix_list, "hidden_helper"), "hidden_helper should not be suggested");
    visitor_free_completions(&prefix_list);

    CompletionList all_list;
    workspace_get_completions(&ws, main_uri, 3, 6, &all_list);
    const CompletionItem *sub_item = completion_find(&all_list, "sub_helper");
    ASSERT_TRUE(completion_has_label(&all_list, "helper_calc"), "Expected helper_calc in empty-prefix completion");
    ASSERT_TRUE(sub_item != NULL, "Expected sub_helper via addpath");
    ASSERT_TRUE(sub_item->documentation != NULL &&
                strstr(sub_item->documentation, "SUB_HELPER Adds one to input.") != NULL,
                "sub_helper documentation should include below-header comment");
    ASSERT_TRUE(!completion_has_label(&all_list, "hidden_helper"), "Unadded subdir function must not appear");
    ASSERT_TRUE(!completion_has_label(&all_list, "local_secret"), "Local variable in other file must not appear");
    visitor_free_completions(&all_list);

    workspace_free(&ws);
    unlink(helper_path);
    unlink(sub_path);
    unlink(hidden_path);
    rmdir(added_dir);
    rmdir(ignored_dir);
    rmdir(ws_dir);
}

int main(void) {
    test_uri_path_roundtrip();
    test_same_dir_definition_and_references();
    test_addpath_and_unadded_subdirs();
    test_in_memory_edits_override_disk();
    test_cross_file_completions();
    printf("PASS: test_workspace\n");
    return 0;
}
