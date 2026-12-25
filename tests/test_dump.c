// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dump.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static O2nDump dump;
static char err[256];

static void folder(const char *path)
{
    if (mkdir(path, 0700)) exit(2);
}

static void put(const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) exit(2);
    fclose(fp);
}

static void complete(const char *path)
{
    char name[256];
    const char *required[] = {"main","main.npdm","rtld"};
    folder(path);
    for (unsigned i=0; i<3; ++i) {
        snprintf(name, sizeof name, "%s/%s", path, required[i]);
        put(name);
    }
}

static int discover(const char *path)
{
    err[0] = 0;
    return o2n_dump_discover(path, &dump, err, sizeof err);
}

int main(int argc, char **argv)
{
    char root[1024];
    snprintf(root, sizeof root, "%s/dumps-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
    if (!mkdtemp(root) || chdir(root)) return 2;
    folder("z");
    folder("Alpha");
    folder(".hidden");
    folder("bare");
    put("ignored");
    char names[6][O2N_NAME_MAX];
    /* Original skips dot folders and returns zero for missing roots. */
    CHECK(o2n_dump_list("absent",names,6)==0);
    CHECK(o2n_dump_list(".",names,0)==0 && o2n_dump_list(".",names,2)==2);
    CHECK(o2n_dump_list(".",names,6)==3);
    CHECK(!strcmp(names[0],"Alpha") && !strcmp(names[1],"bare") && !strcmp(names[2],"z"));
    CHECK(discover("absent")==-1 && *err);
    folder("bare/exefs");
    CHECK(discover("bare")==-1 && *err);
    put("bare/exefs/main");
    /* Black-box requirements beyond main: main.npdm and rtld, sdk optional. */
    CHECK(discover("bare")==-1 && *err && !dump.has_npdm);
    put("bare/exefs/main.npdm");
    CHECK(discover("bare")==-1 && *err && dump.has_npdm);
    put("bare/exefs/rtld");
    CHECK(!discover("bare") && dump.module_count==2 && !*dump.romfs);
    CHECK(!strcmp(dump.dir,"bare") && !strcmp(dump.name,"bare"));
    CHECK(!strcmp(dump.exefs,"bare/exefs") && !dump.exefs_version && !dump.romfs_version);
    folder("bare/romfs.o2n-pack");
    CHECK(!discover("./bare") && !strcmp(dump.romfs,"./bare/romfs"));
    folder("Alpha/base");
    complete("Alpha/base/exefs");
    folder("Alpha/base/romfs");
    CHECK(!discover("Alpha") && !strcmp(dump.exefs,"Alpha/base/exefs"));
    CHECK(!strcmp(dump.romfs,"Alpha/base/romfs"));
    folder("Alpha/updates");
    folder("Alpha/updates/9");
    folder("Alpha/updates/0010");
    folder("Alpha/updates/11");
    folder("Alpha/updates/12x");
    folder("Alpha/updates/12x/romfs");
    folder("Alpha/updates/11/romfs");
    folder("Alpha/updates/11/exefs");
    complete("Alpha/updates/9/exefs");
    complete("Alpha/updates/0010/exefs");
    put("Alpha/updates/0010/exefs/sdk");
    for (int i = 9; i >= 0; --i) {
        char path[128];
        snprintf(path,sizeof path,"Alpha/updates/0010/exefs/subsdk%d",i);
        put(path);
    }
    CHECK(!discover("Alpha") && dump.exefs_version==10 && dump.romfs_version==11);
    CHECK(!strcmp(dump.exefs,"Alpha/updates/0010/exefs"));
    CHECK(!strcmp(dump.romfs,"Alpha/updates/11/romfs"));
    CHECK(dump.has_npdm && dump.module_count==13);
    CHECK(!strcmp(dump.modules[0],"rtld") && !strcmp(dump.modules[1],"main"));
    for (int i=0; i<10; ++i) {
        char name[]="subsdk0";
        name[6] += i;
        CHECK(!strcmp(dump.modules[i+2],name));
    }
    CHECK(!strcmp(dump.modules[12],"sdk"));
    if (failures) return 1;
    if (argc==2 && !strcmp(argv[1],"bench")) {
        clock_t start = clock();
        for (int i=0; i<8000; ++i)
            if (discover("Alpha") || dump.module_count!=13) return 2;
        printf("%.2f K/s\n",8.0*CLOCKS_PER_SEC/(clock()-start));
        return 0;
    }
    /* Data of one version with the program of another. */
    CHECK(o2n_dump_mixed(&dump));
    folder("up");
    folder("up/base");
    complete("up/base/exefs");
    folder("up/base/romfs");
    CHECK(!discover("up") && !o2n_dump_mixed(&dump));
    folder("up/updates");
    folder("up/updates/7");
    complete("up/updates/7/exefs");
    CHECK(!discover("up") && dump.exefs_version==7);
    CHECK(!strcmp(dump.romfs,"up/base/romfs") && !o2n_dump_mixed(&dump)); /* an update without data */
    folder("up/updates/7/romfs");
    CHECK(!discover("up") && dump.romfs_version==7 && !o2n_dump_mixed(&dump));
    folder("up/updates/70");
    complete("up/updates/70/exefs");
    CHECK(!discover("up") && dump.exefs_version==70 && dump.romfs_version==7);
    CHECK(o2n_dump_mixed(&dump));
    CHECK(!discover("bare") && !o2n_dump_mixed(&dump));
    put("Alpha/updates/11/exefs/main");
    CHECK(discover("Alpha")==-1 && *err && dump.exefs_version==11);
    if (failures) return 1;
    puts("DUMP_PASS");
}
