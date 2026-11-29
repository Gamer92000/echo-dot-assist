/* Exercise the real AVRCP state machine without a radio or mixer. */
#include <assert.h>
#include "../../src/hassmic/a2dp.c"

static int abs_on = -1, abs_calls, transmitted;
void btout_absvol(int on, int pct) { (void)pct; abs_on = on; abs_calls++; }
void hci_poke(void) {}
int btout_speaker_volume(void) { return 1; }
int hci_write(const void *p, size_t n) { (void)p; (void)n; transmitted++; return 0; }
void log_private(const char *fmt, ...) { (void)fmt; }

static void ready_at(int state)
{
    struct link *link = &links[0];
    memset(link, 0, sizeof *link);
    link->used = 1; link->avctp = 1;
    link->ch[0] = (struct chan){ .used = 1, .lcid = 1, .rcid = 64 };
    credits = 100;
    memset(&out, 0, sizeof out);
    out.l = link; out.phase = O_READY; out.absvol = state;
    out.sent_v = 64; atomic_store(&echo_volume, 50);
    abs_on = -1; abs_calls = transmitted = 0;
}

int main(void)
{
    assert(a2dp_out_software_volume(-1) == 0);
    /* A reply can arrive after the setter but before controller upkeep applies the request. */
    ready_at(A_PENDING);
    a2dp_out_software_volume(1);
    unsigned char pending = 64;
    out_avrcp_answer(AVC_ACCEPTED, PDU_SET_VOLUME, &pending, 1);
    assert(abs_calls == 0 && out.absvol == A_PENDING);
    ready_at(A_ON);
    spk_want = -1;
    out_avrcp_answer(AVC_CHANGED, PDU_REGISTER, (unsigned char[]){EVENT_VOLUME, 100}, 2);
    assert(spk_want == -1 && transmitted == 0 && abs_calls == 0);
    a2dp_out_software_volume(1);
    out_volume_upkeep(ms());
    assert(abs_calls && abs_on == 0 && "enabling software volume must release full-scale mixer mode");
    assert(out.absvol == A_NO);
    unsigned char level = 100;
    out_avrcp_answer(AVC_INTERIM, PDU_REGISTER, (unsigned char[]){EVENT_VOLUME, 100}, 2);
    out_avrcp_answer(AVC_ACCEPTED, PDU_SET_VOLUME, &level, 1);
    out_volume_upkeep(ms());
    assert(abs_on == 0 && transmitted == 0 && "forced software volume must ignore remote absolute-volume traffic");
    /* Reconnect while enabled: a fresh stream must not negotiate absolute volume. */
    ready_at(A_UNKNOWN);
    out_volume_upkeep(ms());
    assert(out.absvol == A_NO && transmitted == 0);
    /* Switching off restores the ordinary capability negotiation. */
    a2dp_out_software_volume(0);
    out_volume_upkeep(ms());
    assert(out.absvol == A_ASKED && transmitted > 0);
    out_avrcp_answer(AVC_INTERIM, PDU_REGISTER, (unsigned char[]){EVENT_VOLUME, 64}, 2);
    assert(out.absvol == A_PENDING);
    unsigned char accepted = out.sent_v;
    out_avrcp_answer(AVC_ACCEPTED, PDU_SET_VOLUME, &accepted, 1);
    assert(out.absvol == A_ON && abs_on == 1);
    assert(a2dp_out_software_volume(-1) == 0);
    puts("ok: live software-volume override, late AVRCP replies, reconnect, default negotiation restored");
    return 0;
}
