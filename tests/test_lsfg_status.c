#include <o2n/lsfg_status.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char buf[256];
    o2n_lsfg_status_t st;
    o2n_lsfg_status_init(&st);

    o2n_lsfg_status_format(&st, "buildA", "gameA", false, buf, sizeof(buf));
    assert(strcmp(buf, "Off") == 0);

    o2n_lsfg_status_format(&st, "buildA", "gameA", true, buf, sizeof(buf));
    assert(strcmp(buf, "Enabled awaiting launch") == 0);

    st.state = O2N_LSFG_STATE_GENERATING;
    snprintf(st.build_id, sizeof(st.build_id), "buildA");
    snprintf(st.title_id, sizeof(st.title_id), "gameA");
    st.pairs = 600;
    st.generated = 598;
    st.skipped = 2;
    st.partial = true;
    st.valid = true;

    const char *tmp = "/tmp/test_lsfg_status.ini";
    assert(o2n_lsfg_status_write(tmp, &st));

    o2n_lsfg_status_t loaded;
    assert(o2n_lsfg_status_read(tmp, &loaded));
    assert(loaded.state == O2N_LSFG_STATE_GENERATING);
    assert(loaded.pairs == 600 && loaded.generated == 598 && loaded.skipped == 2);
    assert(loaded.partial);

    o2n_lsfg_status_format(&loaded, "buildA", "gameA", true, buf, sizeof(buf));
    assert(strstr(buf, "Last run: Generating | 598 gen / 600 pairs (2 skipped) | partial") != NULL);

    o2n_lsfg_status_format(&loaded, "buildB", "gameA", true, buf, sizeof(buf));
    assert(strstr(buf, "stale") != NULL);

    loaded.state = O2N_LSFG_STATE_FALLBACK;
    snprintf(loaded.reason, sizeof(loaded.reason), "cache_missing");
    loaded.partial = false;
    o2n_lsfg_status_format(&loaded, "buildA", "gameA", true, buf, sizeof(buf));
    assert(strstr(buf, "Last run: Fallback (cache_missing)") != NULL);

    remove(tmp);
    printf("test_lsfg_status: PASS\n");
    return 0;
}
