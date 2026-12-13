#include "ford_v1_jlr_v2.h"
#include "common.h"

#include <lib/subghz/registry.h>
#include <string.h>

#define TAG "FordV1JlrV2"

static const SubGhzBlockConst subghz_protocol_ford_v1_jlr_v2_const = {
    .te_short = 65,
    .te_long = 130,
    .te_delta = 39,
    .min_count_bit_for_found = 144,
};

#define FORD_V1_JLR_V2_DELTA_LONG        36U
#define FORD_V1_JLR_V2_DELTA_DATASYNC    39U
#define FORD_V1_JLR_V2_SILENCE_LONG_MULT 3U
#define FORD_V1_JLR_V2_PREAMBLE_MIN      50
#define FORD_V1_JLR_V2_DATA_BITS         144
#define FORD_V1_JLR_V2_DATA_BYTES        18

static const uint8_t ford_v1_jlr_v2_header[5] = {0xD3, 0x74, 0x54, 0x0E, 0x27};

#define ford_v1_jlr_v2_crc16(data, len) subghz_protocol_blocks_crc16((data), (len), 0x1021, 0x0000)

typedef struct SubGhzProtocolDecoderFordV1JlrV2 {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint8_t raw_bytes[FORD_V1_JLR_V2_DATA_BYTES + 1];
    uint8_t byte_count;

    ManchesterState manchester_state;
    uint16_t preamble_count;

    uint8_t sync_event_idx;
    uint8_t sync_event_count;
    uint8_t sync_events[8];

    uint16_t crc_calc;
    uint8_t crc_ok;
    uint8_t toggle;
    uint8_t button_raw;
} SubGhzProtocolDecoderFordV1JlrV2;

typedef enum {
    FordV1JlrV2StepReset = 0,
    FordV1JlrV2StepPreamble = 1,
    FordV1JlrV2StepSync = 2,
    FordV1JlrV2StepData = 3,
} FordV1JlrV2Step;

const SubGhzProtocolDecoder subghz_protocol_ford_v1_jlr_v2_decoder = {
    .alloc = subghz_protocol_decoder_ford_v1_jlr_v2_alloc,
    .free = subghz_protocol_decoder_common_free,
    .feed = subghz_protocol_decoder_ford_v1_jlr_v2_feed,
    .reset = subghz_protocol_decoder_ford_v1_jlr_v2_reset,
    .get_hash_data = subghz_protocol_decoder_ford_v1_jlr_v2_get_hash_data,
    .serialize = subghz_protocol_decoder_ford_v1_jlr_v2_serialize,
    .deserialize = subghz_protocol_decoder_ford_v1_jlr_v2_deserialize,
    .get_string = subghz_protocol_decoder_ford_v1_jlr_v2_get_string,
};

const SubGhzProtocol subghz_protocol_ford_v1_jlr_v2 = {
    .name = SUBGHZ_PROTOCOL_FORD_V1_JLR_V2_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_315 | SubGhzProtocolFlag_433 | SubGhzProtocolFlag_FM |
            SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save,
    .decoder = &subghz_protocol_ford_v1_jlr_v2_decoder,
    .encoder = NULL,
};

const char* ford_v1_jlr_v2_button_name(uint8_t mask) {
    switch(mask) {
    case 0x00:
        return "Release";
    case 0x01:
        return "Lock";
    case 0x02:
        return "Unlock";
    case 0x04:
        return "Trunk";
    default:
        return NULL;
    }
}

static void ford_v1_jlr_v2_extract(SubGhzProtocolDecoderFordV1JlrV2* instance, const uint8_t* w) {
    instance->toggle = w[5];
    instance->button_raw = w[8];
    instance->generic.btn = (uint8_t)(w[8] & 0x7FU);
    instance->generic.cnt = ((uint32_t)w[9] << 16) | ((uint32_t)w[10] << 8) | w[11];
    instance->generic.serial = ((uint32_t)w[12] << 24) | ((uint32_t)w[13] << 16) |
                               ((uint32_t)w[14] << 8) | w[15];
    uint64_t d = 0;
    for(size_t i = 10; i < FORD_V1_JLR_V2_DATA_BYTES; i++) {
        d = (d << 8) | w[i];
    }
    instance->generic.data = d;
    instance->generic.data_count_bit = FORD_V1_JLR_V2_DATA_BITS;
}

static bool ford_v1_jlr_v2_process_data(SubGhzProtocolDecoderFordV1JlrV2* instance) {
    for(int inv = 0; inv < 2; inv++) {
        uint8_t w[FORD_V1_JLR_V2_DATA_BYTES];
        for(size_t i = 0; i < FORD_V1_JLR_V2_DATA_BYTES; i++) {
            w[i] = inv ? (uint8_t)~instance->raw_bytes[i] : instance->raw_bytes[i];
        }
        if(memcmp(w, ford_v1_jlr_v2_header, sizeof(ford_v1_jlr_v2_header)) != 0) continue;

        uint16_t calc = ford_v1_jlr_v2_crc16(&w[4], 12);
        uint16_t recv = (uint16_t)(((uint16_t)w[16] << 8) | w[17]);
        if(calc != recv) continue;

        memcpy(instance->raw_bytes, w, FORD_V1_JLR_V2_DATA_BYTES);
        instance->crc_calc = calc;
        instance->crc_ok = 1U;
        ford_v1_jlr_v2_extract(instance, w);

        if(instance->base.callback) {
            instance->base.callback(&instance->base, instance->base.context);
        }
        return true;
    }
    return false;
}

void* subghz_protocol_decoder_ford_v1_jlr_v2_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderFordV1JlrV2* instance =
        calloc(1, sizeof(SubGhzProtocolDecoderFordV1JlrV2));
    furi_check(instance);
    instance->base.protocol = &subghz_protocol_ford_v1_jlr_v2;
    instance->generic.protocol_name = instance->base.protocol->name;
    return instance;
}

void subghz_protocol_decoder_ford_v1_jlr_v2_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;

    instance->decoder.parser_step = FordV1JlrV2StepReset;
    instance->decoder.decode_data = 0;
    instance->decoder.decode_count_bit = 0;
    instance->byte_count = 0;
    memset(instance->raw_bytes, 0, sizeof(instance->raw_bytes));
    instance->preamble_count = 0;
    instance->sync_event_idx = 0;
    instance->sync_event_count = 0;
    memset(instance->sync_events, 0, sizeof(instance->sync_events));
    instance->crc_ok = 0;

    manchester_advance(
        instance->manchester_state, ManchesterEventReset, &instance->manchester_state, NULL);
}

void subghz_protocol_decoder_ford_v1_jlr_v2_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;

    uint32_t te_short = subghz_protocol_ford_v1_jlr_v2_const.te_short;
    uint32_t te_long = subghz_protocol_ford_v1_jlr_v2_const.te_long;

    switch(instance->decoder.parser_step) {
    case FordV1JlrV2StepReset:
        if(DURATION_DIFF(duration, te_long) < FORD_V1_JLR_V2_DELTA_LONG) {
            instance->decoder.parser_step = FordV1JlrV2StepPreamble;
            instance->preamble_count = 1;
            instance->decoder.te_last = duration;
        }
        break;

    case FordV1JlrV2StepPreamble:
        if(DURATION_DIFF(duration, te_long) < FORD_V1_JLR_V2_DELTA_LONG) {
            instance->preamble_count++;
            instance->decoder.te_last = duration;
        } else if(DURATION_DIFF(duration, te_short) < FORD_V1_JLR_V2_DELTA_DATASYNC) {
            if(instance->preamble_count >= FORD_V1_JLR_V2_PREAMBLE_MIN) {
                instance->sync_event_idx = 0;
                instance->sync_event_count = 1;
                instance->sync_events[0] =
                    (uint8_t)(level ? ManchesterEventShortHigh : ManchesterEventShortLow);
                instance->decoder.parser_step = FordV1JlrV2StepSync;
            } else {
                instance->decoder.parser_step = FordV1JlrV2StepReset;
            }
        } else {
            if(instance->preamble_count < FORD_V1_JLR_V2_PREAMBLE_MIN) {
                instance->decoder.parser_step = FordV1JlrV2StepReset;
            }
        }
        break;

    case FordV1JlrV2StepSync: {
        uint8_t ev;
        bool is_short = false;

        if(DURATION_DIFF(duration, te_short) < FORD_V1_JLR_V2_DELTA_DATASYNC) {
            ev = (uint8_t)(level ? ManchesterEventShortHigh : ManchesterEventShortLow);
            is_short = true;
        } else if(DURATION_DIFF(duration, te_long) < FORD_V1_JLR_V2_DELTA_DATASYNC) {
            ev = (uint8_t)(level ? ManchesterEventLongHigh : ManchesterEventLongLow);
        } else {
            instance->decoder.parser_step = FordV1JlrV2StepPreamble;
            break;
        }

        instance->sync_event_idx++;
        if(is_short) instance->sync_event_count++;

        if(instance->sync_event_idx < 8) {
            instance->sync_events[instance->sync_event_idx] = ev;
        }

        if(instance->sync_event_count > 2) {
            instance->decoder.decode_data = 0;
            instance->decoder.decode_count_bit = 0;
            instance->byte_count = 0;
            memset(instance->raw_bytes, 0, sizeof(instance->raw_bytes));
            manchester_advance(
                instance->manchester_state,
                ManchesterEventReset,
                &instance->manchester_state,
                NULL);

            if(instance->sync_events[0] == (uint8_t)ManchesterEventShortLow) {
                instance->manchester_state = ManchesterStateMid0;
            }

            instance->decoder.parser_step = FordV1JlrV2StepData;
            for(uint8_t i = 0; i <= instance->sync_event_idx && i < 8; i++) {
                bool data_bit;
                if(manchester_advance(
                       instance->manchester_state,
                       (ManchesterEvent)instance->sync_events[i],
                       &instance->manchester_state,
                       &data_bit)) {
                    instance->decoder.decode_data =
                        (instance->decoder.decode_data << 1) | (data_bit ? 1 : 0);
                    instance->decoder.decode_count_bit++;

                    if((instance->decoder.decode_count_bit & 7) == 0) {
                        uint8_t byte_val = (uint8_t)(instance->decoder.decode_data & 0xFF);
                        if(instance->byte_count < FORD_V1_JLR_V2_DATA_BYTES) {
                            instance->raw_bytes[instance->byte_count] = byte_val;
                            instance->byte_count++;
                        }
                        instance->decoder.decode_data = 0;
                    }
                }
            }
            break;
        }

        if(instance->sync_event_idx >= 7) {
            instance->decoder.parser_step = FordV1JlrV2StepPreamble;
        }
        break;
    }

    case FordV1JlrV2StepData: {
        ManchesterEvent event;

        if(DURATION_DIFF(duration, te_short) < FORD_V1_JLR_V2_DELTA_DATASYNC) {
            event = level ? ManchesterEventShortHigh : ManchesterEventShortLow;
        } else if(DURATION_DIFF(duration, te_long) < FORD_V1_JLR_V2_DELTA_DATASYNC) {
            event = level ? ManchesterEventLongHigh : ManchesterEventLongLow;
        } else {
            subghz_protocol_decoder_ford_v1_jlr_v2_reset(instance);
            break;
        }

        bool data_bit;
        if(manchester_advance(
               instance->manchester_state, event, &instance->manchester_state, &data_bit)) {
            instance->decoder.decode_data =
                (instance->decoder.decode_data << 1) | (data_bit ? 1 : 0);
            instance->decoder.decode_count_bit++;

            if((instance->decoder.decode_count_bit & 7) == 0) {
                uint8_t byte_val = (uint8_t)(instance->decoder.decode_data & 0xFF);
                if(instance->byte_count < FORD_V1_JLR_V2_DATA_BYTES) {
                    instance->raw_bytes[instance->byte_count] = byte_val;
                    instance->byte_count++;
                }
                instance->decoder.decode_data = 0;

                if(instance->byte_count > (FORD_V1_JLR_V2_DATA_BYTES - 1)) {
                    ford_v1_jlr_v2_process_data(instance);
                    subghz_protocol_decoder_ford_v1_jlr_v2_reset(instance);
                }
            }
        }

        instance->decoder.te_last = duration;
        break;
    }
    }
}

uint8_t subghz_protocol_decoder_ford_v1_jlr_v2_get_hash_data(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;
    uint8_t hash = (uint8_t)(instance->crc_calc ^ (instance->crc_calc >> 8));
    for(size_t i = 5; i < FORD_V1_JLR_V2_DATA_BYTES; i++) {
        hash ^= instance->raw_bytes[i];
    }
    return hash;
}

SubGhzProtocolStatus subghz_protocol_decoder_ford_v1_jlr_v2_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);

    if(ret == SubGhzProtocolStatusOk) {
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_hex(
            flipper_format, "Data", instance->raw_bytes, FORD_V1_JLR_V2_DATA_BYTES);

        uint32_t ser_w = instance->generic.serial;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Serial", &ser_w, 1);
        uint32_t btn_w = instance->generic.btn;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_w, 1);
        uint32_t cnt_w = instance->generic.cnt;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt_w, 1);

        FuriString* display = furi_string_alloc();
        const char* btn_name = ford_v1_jlr_v2_button_name(instance->generic.btn);
        if(btn_name) {
            furi_string_printf(
                display, "%s - %s", SUBGHZ_PROTOCOL_FORD_V1_JLR_V2_NAME, btn_name);
        } else {
            furi_string_printf(
                display,
                "%s - Btn %02X",
                SUBGHZ_PROTOCOL_FORD_V1_JLR_V2_NAME,
                instance->generic.btn);
        }
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_string_cstr(
            flipper_format, "Disp", furi_string_get_cstr(display));
        furi_string_free(display);
    }

    return ret;
}

SubGhzProtocolStatus subghz_protocol_decoder_ford_v1_jlr_v2_deserialize(
    void* context,
    FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;

    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_ford_v1_jlr_v2_const.min_count_bit_for_found);

    if(ret == SubGhzProtocolStatusOk) {
        flipper_format_rewind(flipper_format);
        uint8_t raw[FORD_V1_JLR_V2_DATA_BYTES] = {0};
        if(!flipper_format_read_hex(flipper_format, "Data", raw, FORD_V1_JLR_V2_DATA_BYTES)) {
            return SubGhzProtocolStatusErrorParserOthers;
        }
        memcpy(instance->raw_bytes, raw, FORD_V1_JLR_V2_DATA_BYTES);
        instance->crc_calc = ford_v1_jlr_v2_crc16(&raw[4], 12);
        instance->crc_ok =
            (instance->crc_calc == (uint16_t)(((uint16_t)raw[16] << 8) | raw[17])) ? 1U : 0U;
        ford_v1_jlr_v2_extract(instance, raw);
    }

    return ret;
}

void subghz_protocol_decoder_ford_v1_jlr_v2_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderFordV1JlrV2* instance = context;

    const char* btn_name = ford_v1_jlr_v2_button_name(instance->generic.btn);

    furi_string_cat_printf(
        output,
        "%s %ubit\r\n"
        "UID:%08lX\r\n",
        SUBGHZ_PROTOCOL_FORD_V1_JLR_V2_NAME,
        instance->generic.data_count_bit,
        (unsigned long)instance->generic.serial);

    if(btn_name) {
        furi_string_cat_printf(
            output, "Btn:%02X [%s]\r\n", instance->button_raw, btn_name);
    } else {
        furi_string_cat_printf(output, "Btn:%02X\r\n", instance->button_raw);
    }

    uint32_t raw_cnt = instance->generic.cnt;
    uint32_t lin_cnt = (raw_cnt >> 4) * 8U + (7U - ((raw_cnt & 0xFU) >> 1));

    furi_string_cat_printf(
        output,
        "Cnt:%06lX lin:%06lX\r\n"
        "CRC:%04X [%s]",
        (unsigned long)raw_cnt,
        (unsigned long)lin_cnt,
        instance->crc_calc,
        instance->crc_ok ? "OK" : "ERR");
}
