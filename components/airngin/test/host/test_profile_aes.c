/* Provisioning payload + NVS profile storage in both protocol modes (compiled twice: CONFIG_AIRNGIN_USE_AES=0 and 1). */
#include "airngin_profile.h"
#include "nvs_multi_fake.h"
#include "sdkconfig.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define KEY_B64 "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="
#define KEY2_B64 "AQECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="
#define BASE "\"modemSsid\":\"Home\",\"modemPass\":\"wifipass1\",\"projectCode\":\"PRJ123\",\"mqttBroker\":\"mqtt.example.com\"," \
             "\"mqttUser\":\"user-1\",\"mqttPass\":\"pass-1\",\"clientId\":\"client-1\""

static esp_err_t parse(const char *json, airngin_profile *p) { memset(p, 0, sizeof(*p)); return airngin_profile_parse(json, (unsigned)strlen(json), p); }

static airngin_profile sample(const char *key)
{
    airngin_profile p;
    memset(&p, 0, sizeof(p));
    strcpy(p.modemSsid, "Home"); strcpy(p.modemPass, "wifipass1"); strcpy(p.projectCode, "PRJ123");
    strcpy(p.mqttBroker, "mqtt.example.com"); strcpy(p.mqttUser, "user-1"); strcpy(p.mqttPass, "pass-1"); strcpy(p.clientId, "client-1");
    strcpy(p.aesKey, key);
    return p;
}

int main(void)
{
    airngin_profile p, q;
    fk_reset();

#if !CONFIG_AIRNGIN_USE_AES
    /* ===================================== PLAIN build ========================================== */
    /* the payload the real provisioner sends today */
    assert(parse("{" BASE ",\"isUseEncrypted\":false,\"encryptionKey\":\"\",\"encryptionKeyProject\":\"\",\"closeConfig\":true}", &p) == ESP_OK);
    assert(p.aesKey[0] == 0);
    assert(parse("{" BASE "}", &p) == ESP_OK);                                                      /* AES fields absent */
    assert(parse("{" BASE ",\"encryptionKey\":\"" KEY_B64 "\",\"encryptionKeyProject\":\"x\"}", &p) == ESP_OK && p.aesKey[0] == 0);   /* accepted, IGNORED */
    assert(parse("{" BASE ",\"encryptionKey\":\"junk\"}", &p) == ESP_OK);                                                                /* unchanged leniency */
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"" KEY_B64 "\"}", &p) != ESP_OK);   /* never silently switches to AES */
    assert(parse("{" BASE ",\"isUseEncrypted\":\"false\"}", &p) != ESP_OK);

    /* a legacy profile written by an older PLAIN firmware (294-byte blob) stays valid */
    { airngin_profile legacy = sample(""); size_t legacy_n = 294;
      nvs_handle_t h; nvs_open("airngin", NVS_READWRITE, &h); nvs_set_blob(h, "profile", &legacy, legacy_n); nvs_commit(h);
      assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.projectCode, "PRJ123") && q.aesKey[0] == 0); }
    /* save: blob size unchanged, no AES key stored; a stale "aeskey" from an AES firmware is removed */
    { nvs_handle_t h; nvs_open("airngin", NVS_READWRITE, &h); nvs_set_blob(h, "aeskey", KEY_B64, 45); nvs_commit(h);
      p = sample(""); strcpy(p.mqttPass, "pass-2");
      assert(airngin_profile_save(&p) == ESP_OK);
      assert(fk_store[fk_find("profile")].len == 294);
      assert(fk_find("aeskey") < 0 || !fk_store[fk_find("aeskey")].present);
      assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.mqttPass, "pass-2")); }
    assert(airngin_profile_valid(&p));                                                              /* no key needed in PLAIN */
#else
    /* ====================================== AES build =========================================== */
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"" KEY_B64 "\",\"encryptionKeyProject\":\"\"}", &p) == ESP_OK);
    assert(!strcmp(p.aesKey, KEY_B64));
    assert(parse("{" BASE ",\"encryptionKey\":\"" KEY_B64 "\"}", &p) == ESP_OK);                    /* flag omitted: the key decides */
    assert(parse("{" BASE ",\"isUseEncrypted\":false,\"encryptionKey\":\"" KEY_B64 "\"}", &p) != ESP_OK);   /* no silent plaintext */
    assert(parse("{" BASE ",\"isUseEncrypted\":false,\"encryptionKey\":\"\",\"encryptionKeyProject\":\"\"}", &p) != ESP_OK);  /* today's PLAIN payload */
    assert(parse("{" BASE ",\"isUseEncrypted\":true}", &p) != ESP_OK);                              /* key missing */
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"\"}", &p) != ESP_OK);
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8\"}", &p) != ESP_OK);   /* 31 bytes */
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}", &p) != ESP_OK);
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":12345}", &p) != ESP_OK);
    assert(parse("{" BASE ",\"isUseEncrypted\":true,\"encryptionKey\":\"" KEY_B64 "\",\"encryptionKey\":\"" KEY2_B64 "\"}", &p) != ESP_OK);   /* duplicate */
    assert(airngin_profile_parse("{", 1, &p) != ESP_OK);

    p = sample(KEY_B64);
    assert(airngin_profile_valid(&p));
    q = sample(""); assert(!airngin_profile_valid(&q));
    q = sample("garbage"); assert(!airngin_profile_valid(&q));

    /* a legacy PLAIN profile has no key material: AES firmware ignores it and provisioning is required */
    { airngin_profile legacy = sample(""); nvs_handle_t h; nvs_open("airngin", NVS_READWRITE, &h);
      nvs_set_blob(h, "profile", &legacy, 294); nvs_commit(h);
      assert(airngin_profile_load(&q) != ESP_OK && q.projectCode[0] == 0); }

    /* save: two NVS entries in ONE commit; the legacy blob keeps its 294-byte layout */
    fk_reset();
    assert(airngin_profile_save(&p) == ESP_OK);
    assert(fk_store[fk_find("profile")].len == 294 && fk_store[fk_find("aeskey")].len == 45);
    assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.aesKey, KEY_B64) && !memcmp(&q, &p, sizeof(q)));
    { const int commits = fk_commits; assert(airngin_profile_save(&p) == ESP_OK && fk_commits == commits); }   /* identical: nothing written */

    /* replacement and rollback: the previous profile AND key survive a failed save */
    { airngin_profile n = sample(KEY2_B64); strcpy(n.mqttPass, "pass-9");
      fk_fail_commit = 1; assert(airngin_profile_save(&n) != ESP_OK); fk_fail_commit = 0;
      assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.aesKey, KEY_B64) && !strcmp(q.mqttPass, "pass-1"));
      fk_corrupt_profile = 1; assert(airngin_profile_save(&n) != ESP_OK); fk_corrupt_profile = 0;       /* readback differs -> restored */
      assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.aesKey, KEY_B64) && !strcmp(q.mqttPass, "pass-1"));
      assert(airngin_profile_save(&n) == ESP_OK);
      assert(airngin_profile_load(&q) == ESP_OK && !strcmp(q.aesKey, KEY2_B64) && !strcmp(q.mqttPass, "pass-9")); }
    /* first-ever save that fails leaves nothing behind */
    fk_reset(); fk_corrupt_profile = 1; assert(airngin_profile_save(&p) != ESP_OK); fk_corrupt_profile = 0;
    assert(airngin_profile_load(&q) != ESP_OK);
    q = sample(""); assert(airngin_profile_save(&q) != ESP_OK);                                      /* AES profile without key refused */
#endif
#if CONFIG_AIRNGIN_USE_AES
    puts("profile tests passed (AES build)");
#else
    puts("profile tests passed (PLAIN build)");
#endif
    return 0;
}
