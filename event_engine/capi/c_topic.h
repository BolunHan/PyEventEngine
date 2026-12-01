#ifndef C_EVENTENGINE_TOPIC_H
#define C_EVENTENGINE_TOPIC_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <cbase/nt/pthread_nt_compat.h>
#include <cbase/nt/regex_nt_compat.h>
#else
#include <pthread.h>
#include <regex.h>
#endif

#include <cbase/allocator_protocol/c_allocator_protocol.h>
#include <cbase/bytemap/c_bytemap.h>
#include <cbase/bytemap/xxh3.h>

#include <event_engine/capi/c_ret_code.h>

#ifndef DEFAULT_TOPIC_SEP
#define DEFAULT_TOPIC_SEP '.'
#endif

#ifndef DEFAULT_OPTION_SEP
#define DEFAULT_OPTION_SEP '|'
#endif

#ifndef DEFAULT_RANGE_BRACKETS
#define DEFAULT_RANGE_BRACKETS "()"
#endif

#ifndef DEFAULT_WILDCARD_BRACKETS
#define DEFAULT_WILDCARD_BRACKETS "{}"
#endif

#ifndef DEFAULT_WILDCARD_MARKER
#define DEFAULT_WILDCARD_MARKER '+'
#endif

#ifndef DEFAULT_PATTERN_DELIM
#define DEFAULT_PATTERN_DELIM '/'
#endif

static bytemap* GLOBAL_INTERNAL_MAP = NULL;

typedef enum evt_topic_type {
    TOPIC_PART_EXACT = 0,
    TOPIC_PART_ANY = 1,
    TOPIC_PART_RANGE = 2,
    TOPIC_PART_PATTERN = 3
} evt_topic_type;

union evt_topic_part_variant;

// Common header - must be first in every variant
typedef struct evt_topic_part {
    evt_topic_type                ttype;
    union evt_topic_part_variant* next;
} evt_topic_part;

// Exact match: literal string segment
typedef struct evt_topic_exact {
    evt_topic_part header;
    char*          part;
    size_t         part_len;
} evt_topic_exact;

// Wildcard: matches any single segment (e.g., '+')
// Optional name for binding (e.g., "+user_id")
typedef struct evt_topic_any {
    evt_topic_part header;
    char*          name;  // may be NULL
    size_t         name_len;
} evt_topic_any;

// Range: matches one of several literals, like "(user|admin|guest)"
typedef struct evt_topic_range {
    evt_topic_part header;
    char**         options;        // array of option string.
    size_t*        option_length;  // length of each option
    size_t         num_options;    // count
    char*          literal;        // original literal string (for reference)
    size_t         literal_len;    // length of literal string
} evt_topic_range;

// Pattern: full regex on the entire topic key (not per-part!)
// NOTE: Typically only allowed as a *single* part in a topic,
//       e.g., evt_topic = [ evt_topic_pattern ]
typedef struct evt_topic_pattern {
    evt_topic_part header;
    char*          pattern;
    size_t         pattern_len;
} evt_topic_pattern;

// Unified evt_topic_part_variant as a tagged union
typedef union evt_topic_part_variant {
    evt_topic_part    header;
    evt_topic_exact   exact;
    evt_topic_any     any;
    evt_topic_range   range;
    evt_topic_pattern pattern;
} evt_topic_part_variant;

// Full topic = sequence of parts + metadata
typedef struct evt_topic {
    evt_topic_part_variant* parts;  // head of linked list
    size_t                  n;      // number of parts
    uint64_t                hash;   // cached hash (for fast compare)
    char*                   key;    // interned key string, e.g., "a.b.c"
    size_t                  key_len;
    int                     is_exact;
} evt_topic;

typedef struct evt_topic_match {
    int                     matched;      // 1 if matched, for this part alone, 0 otherwise
    evt_topic_part_variant* part_a;       // matched part from topic_a
    evt_topic_part_variant* part_b;       // matched part from topic_b
    char*                   literal;      // matched literal string, which is a borrowed pointer from part_a or part_b, if there is any.
    size_t                  literal_len;  // length of matched literal
    struct evt_topic_match* next;         // next match result in linked list
} evt_topic_match;

// --- Function Declarations ---

/*
 * @brief Get the global internal map for topic key deduplication.
 *
 * @param allocator The allocator_protocol to use if the map needs to be created.
 * @return The global bytemap for internalized topics.
 */
static inline bytemap* c_get_global_internal_map(allocator_protocol* allocator);

/*
 * @brief Create a new evt_topic from a key string using the given allocator.
 *
 * @param key The topic key string.
 * @param key_len The length of the key string. If 0, the length is determined using strlen.
 * @param allocator The allocator_protocol to use for internal allocations. If NULL, standard malloc/free are used.
 * @return Pointer to a new evt_topic on success; NULL on failure.
 */
static inline evt_topic* c_topic_new(const char* key, size_t key_len, allocator_protocol* allocator);

/*
 * @brief Clear all parts and internal state of a evt_topic without freeing the topic structure itself.
 *
 * @param topic The evt_topic to clear.
 */
static inline void c_topic_clear(evt_topic* topic);

/*
 * @brief Free a evt_topic and all its parts, including the topic structure itself.
 *
 * @param topic The evt_topic to free.
 */
static inline void c_topic_free(evt_topic* topic);

/*
 * @brief Internalize the topic key string into a global map for deduplication.
 *
 * @param topic The evt_topic to internalize.
 * @param key The topic key string.
 * @param key_len The length of the key string.
 * @return EVT_RET_OK on success, error code otherwise.
 */
static inline int c_topic_internalize(evt_topic* topic, const char* key, size_t key_len);

/*
 * @brief Append a part to the evt_topic.
 * For a manual control of initializing evt_topic parts.
 * Note that in this way, the evt_topic is not internalized automatically and key literal is not updated.
 *
 * @param topic The evt_topic to append to.
 * @param s The part string.
 * @param len The length of the part string. If 0, the length is determined using strlen.
 * @param ttype The evt_topic_type of the part.
 * @return EVT_RET_OK on success, error code otherwise.
 */
static inline int c_topic_append(evt_topic* topic, const char* s, size_t len, evt_topic_type ttype);

/*
 * @brief Parse a topic key string into its constituent parts and populate the evt_topic structure.
 *
 * @note for a Range topic part, the option[] array does not owns the memory, but the literal field does.
 *
 * @param topic The evt_topic to populate.
 * @param key The topic key string.
 * @param key_len The length of the key string. If 0, the length is determined using strlen.
 * @return EVT_RET_OK on success, error code otherwise.
 */
static inline int c_topic_parse(evt_topic* topic, const char* key, size_t key_len);

/*
 * @brief Assign a new key to an existing evt_topic, re-parsing and internalizing it.
 * Suitable for lazy initialization or reassignment.
 *
 * @param topic The evt_topic to assign to.
 * @param key The new topic key string.
 * @param key_len The length of the key string. If 0, the length is determined using strlen.
 * @return EVT_RET_OK on success, error code otherwise.
 */
static inline int c_topic_assign(evt_topic* topic, const char* key, size_t key_len);

/*
 * @brief Update the internalized key literal of the evt_topic based on its parts.
 * Useful after manual modifications to the parts.
 *
 * @param topic The evt_topic to update.
 * @return EVT_RET_OK on success, error code otherwise.
 */
static inline int c_topic_update_literal(evt_topic* topic);

/*
 * @brief Match two evt_topics and produce a linked list of evt_topic_match.
 *
 * @param topic_a The first evt_topic to match.
 * @param topic_b The second evt_topic to match.
 * @param out Pointer to an existing evt_topic_match to reuse as the head of the result list.
 *            If NULL, a new list is created using the allocator from topic_a.
 * @return Pointer to the head of the evt_topic_match linked list; NULL on failure.
 */
static inline evt_topic_match* c_topic_match(evt_topic* topic_a, evt_topic* topic_b, evt_topic_match* out);

/*
 * @brief New a evt_topic_match and link to the previous node, if provided.
 *
 * @param prev The previous node, can be NULL if there is not any.
 * @param allocator The allocator_protocol to use for allocation.
 * @return Pointer to a new evt_topic_match on success; NULL on failure.
 */
static inline evt_topic_match* c_topic_match_new(evt_topic_match* prev, allocator_protocol* allocator);

/*
 * @brief Free a linked list of evt_topic_match.
 *
 * @param res The head of the evt_topic_match linked list to free.
 */
static inline void c_topic_match_free(evt_topic_match* res);

/*
 * @brief Efficiently match two evt_topics and return true when they match, false otherwise.
 * This function does not allocate or fill match result structures.
 *
 * @param topic_a The first evt_topic to match.
 * @param topic_b The second evt_topic to match.
 * @return true when matched, false otherwise.
 */
static inline bool c_topic_match_bool(evt_topic* topic_a, evt_topic* topic_b);

// --- Implementations ---

static inline bytemap* c_get_global_internal_map(allocator_protocol* allocator) {
    if (!GLOBAL_INTERNAL_MAP) GLOBAL_INTERNAL_MAP = c_bytemap_new(0, sizeof(void*), allocator);
    return GLOBAL_INTERNAL_MAP;
}

static inline evt_topic* c_topic_new(const char* key, size_t key_len, allocator_protocol* allocator) {
    // Note that when key is NULL, key_len is ignored
    if (key && key_len == 0) key_len = strlen(key);
    else if (!key) key_len = 0;

    if (key && GLOBAL_INTERNAL_MAP) {
        evt_topic* internalized = NULL;
        if (c_bytemap_get(GLOBAL_INTERNAL_MAP, key, key_len, (char*) (&internalized), NULL) == BYTEMAP_OK) return internalized;
    }

    evt_topic* topic = (evt_topic*) c_ap_alloc(sizeof(evt_topic), allocator);
    if (!topic) return NULL;

    topic->parts = NULL;
    topic->n = 0;
    topic->hash = 0;
    topic->key = NULL;
    topic->key_len = 0;
    topic->is_exact = 1;  // Always initialize as exact

    // If no key provided, return empty topic and not internalized
    if (!key || key_len == 0) return topic;

    if (c_topic_parse(topic, key, key_len) != EVT_RET_OK) {
        c_topic_free(topic);
        topic = NULL;
        return NULL;
    }

    // Assign and internalize key
    if (c_topic_internalize(topic, key, key_len) != EVT_RET_OK) {
        c_topic_free(topic);
        topic = NULL;
    }

    return topic;
}

static inline void c_topic_clear(evt_topic* topic) {
    if (!topic) return;

    evt_topic_part_variant* curr = topic->parts;
    while (curr) {
        evt_topic_part_variant* next = curr->header.next;

        switch (curr->header.ttype) {
            case TOPIC_PART_EXACT: {
                c_ap_free(curr->exact.part);
                c_ap_free(curr);
                break;
            }
            case TOPIC_PART_ANY: {
                c_ap_free(curr->any.name);
                c_ap_free(curr);
                break;
            }
            case TOPIC_PART_RANGE: {
                c_ap_free(curr->range.options);
                c_ap_free(curr->range.literal);
                c_ap_free(curr);
                break;
            }
            case TOPIC_PART_PATTERN: {
                c_ap_free(curr->pattern.pattern);
                c_ap_free(curr);
                break;
            }
            default:
                // Unknown type
                c_ap_free(curr);
                break;
        }

        curr = next;
    }

    if (GLOBAL_INTERNAL_MAP) {
        // Note: c_bytemap_pop will also free the key string from the map.
        evt_topic* internalized = NULL;
        if (c_bytemap_get(GLOBAL_INTERNAL_MAP, topic->key, topic->key_len, (char*) (&internalized), NULL) == BYTEMAP_OK && internalized == topic) {
            c_bytemap_pop(GLOBAL_INTERNAL_MAP, topic->key, topic->key_len, 0, NULL, NULL);
        }
    }

    topic->key = NULL;
    topic->parts = NULL;
    topic->n = 0;
    topic->hash = 0;
    topic->is_exact = 1;  // Always reset to exact
}

static inline void c_topic_free(evt_topic* topic) {
    c_topic_clear(topic);
    c_ap_free(topic);
}

static inline int c_topic_internalize(evt_topic* topic, const char* key, size_t key_len) {
    if (!topic || !key) return EVT_RET_ERR_INVALID_INPUT;

    allocator_protocol* allocator = c_ap_protocol_from_ptr(topic);
    int                 ret_code = EVT_RET_ERR_OOM;

    // Step 1: Get global internal map
    if (!GLOBAL_INTERNAL_MAP) {
        c_get_global_internal_map(allocator);
        if (!GLOBAL_INTERNAL_MAP) goto exit;
    }

    // Step 2: Deregister previous key if any
    if (topic->key) {
        evt_topic* existing = NULL;
        c_bytemap_get(GLOBAL_INTERNAL_MAP, topic->key, topic->key_len, (char*) (&existing), NULL);
        if (existing == topic) {
            c_bytemap_pop(GLOBAL_INTERNAL_MAP, topic->key, topic->key_len, 0, NULL, NULL);
        }
        // To avoid dangling pointers on c_bytemap_set failed, clear previous key info.
        topic->key = NULL;
        topic->key_len = 0;
        topic->hash = 0;
    }

    // Step 3: Register topic
    bytemap_entry* entry = NULL;
    if (c_bytemap_set_ptr(GLOBAL_INTERNAL_MAP, key, key_len, (void*) topic, 0, &entry) != BYTEMAP_OK) goto exit;

    // Step 3: Log the internalized key
    topic->key = (char*) entry->key;
    topic->key_len = entry->key_length;
    topic->hash = entry->hash;

    // Already internalized
    ret_code = EVT_RET_OK;

exit:
    return ret_code;
}

static inline int c_topic_append(evt_topic* topic, const char* s, size_t len, evt_topic_type ttype) {
    if (!topic || !s) return EVT_RET_ERR_INVALID_INPUT;
    if (len == 0) len = strlen(s);
    if (!len) return EVT_RET_ERR_INVALID_INPUT;

    allocator_protocol* allocator = c_ap_protocol_from_ptr(topic);
    int                 ret_code = EVT_RET_ERR_OOM;
    char*               internal = (char*) c_ap_alloc(len + 1, allocator);

    if (!internal) goto exit;
    memcpy(internal, s, len);
    internal[len] = '\0';

    // Append to topic parts
    evt_topic_part_variant* tp = (evt_topic_part_variant*) c_ap_alloc(sizeof(evt_topic_part_variant), allocator);
    if (!tp) {
        c_ap_free(internal);
        goto exit;
    }

    switch (ttype) {
        case TOPIC_PART_EXACT: {
            tp->header.ttype = TOPIC_PART_EXACT;
            tp->header.next = NULL;
            tp->exact.part = internal;
            tp->exact.part_len = len;
            break;
        }
        case TOPIC_PART_ANY: {
            tp->header.ttype = TOPIC_PART_ANY;
            tp->header.next = NULL;
            tp->any.name = internal;
            tp->any.name_len = len;
            break;
        }
        case TOPIC_PART_RANGE: {
            // Note: Options are expected to be separated by DEFAULT_OPTION_SEP = '|' or '\0' if reconstructed from internal string.
            // The Options array are allocated with a quick count of DEFAULT_OPTION_SEP or NUL, the allocated buffer might be larger than needed
            size_t option_count = 1;
            for (size_t i = 0; i < len; i++) {
                if (internal[i] == DEFAULT_OPTION_SEP || internal[i] == '\0') {
                    option_count++;
                }
            }

            // Allocate options array
            char** options = (char**) c_ap_alloc(option_count * (sizeof(char*) + sizeof(size_t)), allocator);
            if (!options) {
                c_ap_free(internal);
                c_ap_free(tp);
                goto exit;
            }

            // Assign options array pointing to internal strings
            size_t* option_length = (size_t*) ((char*) options + option_count * sizeof(char*));
            size_t  opt_idx = 0;
            char*   start = internal;
            option_count = 0;  // Reset counting
            for (size_t i = 0; i <= len; i++) {
                if (i == len || internal[i] == DEFAULT_OPTION_SEP || internal[i] == '\0') {
                    size_t opt_len = &internal[i] - start;
                    // Case 1: valid option string
                    if (opt_len) {
                        options[opt_idx] = start;
                        option_length[opt_idx] = opt_len;
                        option_count++;
                        opt_idx++;
                    }
                    // an empty string
                    else {
                        ;
                    }
                    // If DEFAULT_OPTION_SEP is not NUL, which normally is not.
                    // The internal literal string is modified to make each char* option to be nul-terminated.
                    internal[i] = '\0';
                    if (i < len) {
                        start = &internal[i + 1];
                    }
                }
            }

            tp->header.ttype = TOPIC_PART_RANGE;
            tp->header.next = NULL;
            tp->range.options = options;
            tp->range.option_length = option_length;
            tp->range.num_options = option_count;
            tp->range.literal = internal;
            tp->range.literal_len = len;
            break;
        }
        case TOPIC_PART_PATTERN: {
            tp->header.ttype = TOPIC_PART_PATTERN;
            tp->header.next = NULL;
            tp->pattern.pattern = internal;
            tp->pattern.pattern_len = len;
            break;
        }
        default: {
            // Unknown type
            c_ap_free(internal);
            c_ap_free(tp);
            goto exit;
        }
    }

    // Append to linked list
    if (!topic->parts) {
        topic->parts = tp;
    }
    else {
        evt_topic_part_variant* curr = topic->parts;
        while (curr->header.next) curr = curr->header.next;
        curr->header.next = tp;
    }

    topic->n += 1;
    if (ttype != TOPIC_PART_EXACT) topic->is_exact = 0;
    ret_code = EVT_RET_OK;

exit:
    return ret_code;
}

static inline int c_topic_parse(evt_topic* topic, const char* key, size_t key_len) {
    if (!topic || !key) return EVT_RET_ERR_INVALID_INPUT;
    if (key_len == 0) key_len = strlen(key);
    if (key_len == 0) return EVT_RET_ERR_INVALID_INPUT;

    int    ret_code = EVT_RET_ERR_INVALID_INPUT;

    size_t i = 0;
    while (i < key_len) {
        /* Check for pattern: "./" */
        if ((i == 0 && key[0] == DEFAULT_PATTERN_DELIM) ||
            (i + 1 < key_len && key[i] == DEFAULT_TOPIC_SEP && key[i + 1] == DEFAULT_PATTERN_DELIM)) {

            size_t  content_start = key[i] == DEFAULT_TOPIC_SEP ? i + 2 : 1;
            size_t  j = content_start;
            uint8_t found_close = 0;

            while (j < key_len) {
                if ((j == key_len - 1 && key[j] == DEFAULT_PATTERN_DELIM) ||
                    (j + 1 < key_len && key[j] == DEFAULT_PATTERN_DELIM && key[j + 1] == DEFAULT_TOPIC_SEP)) {
                    /* Found closing "/." */
                    size_t content_len = j - content_start;
                    ret_code = c_topic_append(topic, key + content_start, content_len, TOPIC_PART_PATTERN);
                    if (ret_code != EVT_RET_OK) {
                        goto exit;
                    }
                    i = j + 2; /* advance past "/." */
                    found_close = 1;
                    break;
                }
                j++;
            }

            if (!found_close) {
                ret_code = EVT_RET_ERR_INVALID_INPUT;
                goto exit; /* unclosed pattern */
            }
            continue;
        }

        /* Parse normal token up to next '.' that is not part of "./" */
        size_t token_start = i;
        size_t token_len = 0;

        while (i < key_len) {
            if (key[i] == DEFAULT_TOPIC_SEP) {
                /* If next char is '/', this '.' is part of "./" -> stop here */
                if (i + 1 < key_len && key[i + 1] == DEFAULT_PATTERN_DELIM) {
                    break;
                }
                /* Otherwise, this '.' ends the current token */
                break;
            }
            i++;
            token_len++;
        }

        /* Append token if non-empty */
        if (token_len > 0) {
            const char* tok = key + token_start;

            if (token_len >= 2 &&
                tok[0] == DEFAULT_WILDCARD_MARKER) {
                ret_code = c_topic_append(topic, tok + 1, token_len - 1, TOPIC_PART_ANY);
                if (ret_code != EVT_RET_OK) {
                    goto exit;
                }
            }
            else if (token_len >= 3 && tok[0] == DEFAULT_WILDCARD_BRACKETS[0] && tok[token_len - 1] == DEFAULT_WILDCARD_BRACKETS[1]) {
                ret_code = c_topic_append(topic, tok + 1, token_len - 2, TOPIC_PART_ANY);
                if (ret_code != EVT_RET_OK) {
                    goto exit;
                }
            }
            else if (token_len >= 3 && tok[0] == DEFAULT_RANGE_BRACKETS[0] && tok[token_len - 1] == DEFAULT_RANGE_BRACKETS[1]) {
                ret_code = c_topic_append(topic, tok + 1, token_len - 2, TOPIC_PART_RANGE);
                if (ret_code != EVT_RET_OK) {
                    goto exit;
                }
            }
            else {
                ret_code = c_topic_append(topic, tok, token_len, TOPIC_PART_EXACT);
                if (ret_code != EVT_RET_OK) {
                    goto exit;
                }
            }
        }

        /* Consume the terminating '.' only if it's not part of "./" */
        if (i < key_len && key[i] == DEFAULT_TOPIC_SEP) {
            if (i + 1 >= key_len || key[i + 1] != DEFAULT_PATTERN_DELIM) {
                i++; /* consume the separator */
            }
            /* else: leave i at '.' so next loop sees "./" */
        }
    }
    ret_code = EVT_RET_OK;

exit:
    return ret_code;
}

static inline int c_topic_assign(evt_topic* topic, const char* key, size_t key_len) {
    if (!topic || !key) return EVT_RET_ERR_INVALID_INPUT;

    int ret_code = EVT_RET_ERR_INVALID_INPUT;

    // Free existing parts
    c_topic_clear(topic);

    topic->parts = NULL;
    topic->n = 0;
    topic->hash = 0;
    topic->key = NULL;
    topic->key_len = 0;

    // Parse new key
    ret_code = c_topic_parse(topic, key, key_len);
    if (ret_code != EVT_RET_OK) goto exit;

    // Internalize new key
    ret_code = c_topic_internalize(topic, key, key_len);
    if (ret_code != EVT_RET_OK) goto exit;
    ret_code = EVT_RET_OK;

exit:
    return ret_code;
}

static inline int c_topic_update_literal(evt_topic* topic) {
    if (!topic) return EVT_RET_ERR_INVALID_INPUT;

    allocator_protocol* allocator = c_ap_protocol_from_ptr(topic);
    int                 ret_code = EVT_RET_ERR_OOM;

    // Reconstruct key literal from parts
    size_t                  total_len = 0;
    evt_topic_part_variant* curr = topic->parts;
    while (curr) {
        switch (curr->header.ttype) {
            case TOPIC_PART_EXACT:
                total_len += curr->exact.part_len;
                break;
            case TOPIC_PART_ANY:
                total_len += 2 + curr->any.name_len;  // +2 for brackets
                break;
            case TOPIC_PART_RANGE:
                total_len += 2 + curr->range.literal_len;  // +2 for brackets
                break;
            case TOPIC_PART_PATTERN:
                total_len += 2 + curr->pattern.pattern_len;  // +2 for delimiters
                break;
            default:
                goto exit;
        }
        if (curr->header.next) {
            total_len += 1;  // for separator
        }
        curr = curr->header.next;
    }

    char* key_literal = (char*) c_ap_alloc(total_len + 1, allocator);
    if (!key_literal) goto exit;

    size_t pos = 0;
    curr = topic->parts;
    while (curr) {
        switch (curr->header.ttype) {
            case TOPIC_PART_EXACT:
                memcpy(&key_literal[pos], curr->exact.part, curr->exact.part_len);
                pos += curr->exact.part_len;
                break;
            case TOPIC_PART_ANY:
                key_literal[pos++] = DEFAULT_WILDCARD_BRACKETS[0];
                memcpy(&key_literal[pos], curr->any.name, curr->any.name_len);
                pos += curr->any.name_len;
                key_literal[pos++] = DEFAULT_WILDCARD_BRACKETS[1];
                break;
            case TOPIC_PART_RANGE:
                key_literal[pos++] = DEFAULT_RANGE_BRACKETS[0];
                memcpy(&key_literal[pos], curr->range.literal, curr->range.literal_len);
                // literal of the range part has been modified replacing '|' with '\0', so we need to reconstruct it here.
                for (size_t i = 0; i < curr->range.literal_len; i++) {
                    if (key_literal[pos + i] == '\0') {
                        key_literal[pos + i] = DEFAULT_OPTION_SEP;
                    }
                }
                pos += curr->range.literal_len;
                key_literal[pos++] = DEFAULT_RANGE_BRACKETS[1];
                break;
            case TOPIC_PART_PATTERN:
                key_literal[pos++] = DEFAULT_PATTERN_DELIM;
                memcpy(&key_literal[pos], curr->pattern.pattern, curr->pattern.pattern_len);
                pos += curr->pattern.pattern_len;
                key_literal[pos++] = DEFAULT_PATTERN_DELIM;
                break;
            default:
                c_ap_free(key_literal);
                goto exit;
        }
        if (curr->header.next) {
            key_literal[pos++] = DEFAULT_TOPIC_SEP;
        }
        curr = curr->header.next;
    }
    key_literal[pos] = '\0';

    // Internalize new key, the temp key_literal must be freed afterwards
    ret_code = c_topic_internalize(topic, key_literal, total_len);
    if (ret_code != EVT_RET_OK) {
        c_ap_free(key_literal);
        goto exit;
    }
    // c_topic_internalize will always create a copy in the global map for safety,
    // so we can free the temporary key_literal here.
    c_ap_free(key_literal);
    ret_code = EVT_RET_OK;

exit:
    return ret_code;
}

static inline evt_topic_match* c_topic_match(evt_topic* topic_a, evt_topic* topic_b, evt_topic_match* out) {
    if (!topic_a || !topic_b) {
        return NULL;
    }

    allocator_protocol* allocator = c_ap_protocol_from_ptr(topic_a);

    // Short-circuit 0: Same topic address or same topic literal
    if (topic_a == topic_b || (topic_a->key && topic_b->key && topic_a->key_len && topic_a->key_len == topic_b->key_len && !strcmp(topic_a->key, topic_b->key))) {
        if (out) {
            out->part_a = topic_a->parts;
            out->part_b = topic_b->parts;
            c_topic_match_free(out->next);
            out->next = NULL;
            out->matched = 1;
            out->literal = topic_a->key;
            out->literal_len = topic_a->key_len;
            return out;
        }

        evt_topic_match* res = c_topic_match_new(NULL, allocator);
        if (!res) return NULL;

        res->part_a = topic_a->parts;
        res->part_b = topic_b->parts;
        res->next = NULL;
        res->matched = 1;
        res->literal = topic_a->key;
        res->literal_len = topic_a->key_len;
        return res;
    }

    evt_topic_part_variant* part_a = topic_a->parts;
    evt_topic_part_variant* part_b = topic_b->parts;
    evt_topic_match*        res = out;
    evt_topic_match*        tmp_alloc = NULL;
    evt_topic_match*        head = res;
    evt_topic_match*        tail = NULL;
    evt_topic_part_variant* part_exact;
    evt_topic_part_variant* part_other;

    while (part_a && part_b) {
        // Step 0: Prepare out node
        if (!res) {
            res = c_topic_match_new(NULL, allocator);
            if (!res) {
                if (tmp_alloc) c_topic_match_free(tmp_alloc);
                goto unlock_and_null;
            }

            // Link to tail if exists
            if (tail) {
                tail->next = res;
            }

            // Track head and tail and temp allocations
            if (!head) head = res;

            if (!tmp_alloc) {
                tmp_alloc = res;
            }
        }
        res->part_a = part_a;
        res->part_b = part_b;
        res->matched = 0;

        // Step 1: Determine which part is exact
        if (part_a->header.ttype == TOPIC_PART_EXACT) {
            part_exact = part_a;
            part_other = part_b;
        }
        else if (part_b->header.ttype == TOPIC_PART_EXACT) {
            part_exact = part_b;
            part_other = part_a;
        }
        else {
            // Either part is an exact, match fails and early exits
            res->matched = 0;
            goto unlock_and_return;
        }

        // Step 2: Match exact part against other part
        switch (part_other->header.ttype) {
            case TOPIC_PART_EXACT: {
                if (part_exact->exact.part_len == part_other->exact.part_len &&
                    memcmp(part_exact->exact.part, part_other->exact.part, part_exact->exact.part_len) == 0) {
                    res->matched = 1;
                    res->literal = part_exact->exact.part;
                    res->literal_len = part_exact->exact.part_len;
                }
                else {
                    res->matched = 0;
                    goto unlock_and_return;
                }
                break;
            }
            case TOPIC_PART_ANY: {
                res->matched = 1;
                res->literal = part_exact->exact.part;
                res->literal_len = part_exact->exact.part_len;
                break;
            }
            case TOPIC_PART_RANGE: {
                int found = 0;
                for (size_t i = 0; i < part_other->range.num_options; i++) {
                    if (part_other->range.option_length[i] == part_exact->exact.part_len && memcmp(part_other->range.options[i], part_exact->exact.part, part_exact->exact.part_len) == 0) {
                        res->matched = 1;
                        res->literal = part_exact->exact.part;
                        res->literal_len = part_exact->exact.part_len;
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    res->matched = 0;
                    goto unlock_and_return;
                }
                break;
            }
            case TOPIC_PART_PATTERN: {
                regex_t regex;
                int     compile_ret = regcomp(&regex, part_other->pattern.pattern, REG_EXTENDED);
                if (compile_ret) {
                    res->matched = 0;
                    goto unlock_and_return;
                }

                int regex_ret = regexec(&regex, part_exact->exact.part, 0, NULL, 0);
                regfree(&regex);
                if (!regex_ret) {
                    res->matched = 1;
                }
                else {
                    res->matched = 0;
                    goto unlock_and_return;
                }
                break;
            }
            default: {
                res->matched = 0;
                goto unlock_and_return;
            }
        }

        // Step 3: Onward the loops
        part_a = part_a->header.next;
        part_b = part_b->header.next;
        tail = res;
        res = res->next;
    }

    // Any residual part is consider a mis-match
    if (part_a || part_b) {
        if (!res) {
            res = c_topic_match_new(NULL, allocator);
            if (!res) {
                if (tmp_alloc) c_topic_match_free(tmp_alloc);
                goto unlock_and_null;
            }

            // Link to tail if exists
            if (tail) {
                tail->next = res;
            }

            // Track head and tail and temp allocations
            if (!head) head = res;
        }

        res->part_a = part_a;
        res->part_b = part_b;
        res->matched = 0;
    }

unlock_and_return:
    return head;

unlock_and_null:
    return NULL;
}

static inline evt_topic_match* c_topic_match_new(evt_topic_match* prev, allocator_protocol* allocator) {
    evt_topic_match* res = (evt_topic_match*) c_ap_alloc(sizeof(evt_topic_match), allocator);
    if (!res) return NULL;
    if (prev) prev->next = res;
    return res;
}

static inline void c_topic_match_free(evt_topic_match* res) {
    if (!res) return;

    evt_topic_match* curr = res;
    while (curr) {
        evt_topic_match* next = curr->next;
        c_ap_free(curr);
        curr = next;
    }
}

static inline bool c_topic_match_bool(evt_topic* topic_a, evt_topic* topic_b) {
    if (!topic_a || !topic_b) {
        return false;
    }
    // Short-circuit: Same topic address or same topic literal
    if (topic_a == topic_b || (topic_a->key && topic_b->key && topic_a->key_len && topic_a->key_len == topic_b->key_len && !strcmp(topic_a->key, topic_b->key))) {
        return true;
    }
    evt_topic_part_variant* part_a = topic_a->parts;
    evt_topic_part_variant* part_b = topic_b->parts;
    evt_topic_part_variant* part_exact;
    evt_topic_part_variant* part_other;
    while (part_a && part_b) {
        // Determine which part is exact
        if (part_a->header.ttype == TOPIC_PART_EXACT) {
            part_exact = part_a;
            part_other = part_b;
        }
        else if (part_b->header.ttype == TOPIC_PART_EXACT) {
            part_exact = part_b;
            part_other = part_a;
        }
        else {
            // If neither is exact, match fails
            return false;
        }
        // Match exact part against other part
        switch (part_other->header.ttype) {
            case TOPIC_PART_EXACT:
                if (part_exact->exact.part_len == part_other->exact.part_len &&
                    memcmp(part_exact->exact.part, part_other->exact.part, part_exact->exact.part_len) == 0) {
                    // matched
                }
                else {
                    return false;
                }
                break;
            case TOPIC_PART_ANY:
                // always matches
                break;
            case TOPIC_PART_RANGE: {
                int found = 0;
                for (size_t i = 0; i < part_other->range.num_options; i++) {
                    if (part_other->range.option_length[i] == part_exact->exact.part_len && memcmp(part_other->range.options[i], part_exact->exact.part, part_exact->exact.part_len) == 0) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    return false;
                }
                break;
            }
            case TOPIC_PART_PATTERN: {
                regex_t regex;
                int     compile_ret = regcomp(&regex, part_other->pattern.pattern, REG_EXTENDED);
                if (compile_ret) {
                    return false;
                }
                int regex_ret = regexec(&regex, part_exact->exact.part, 0, NULL, 0);
                regfree(&regex);
                if (regex_ret) {
                    return false;
                }
                break;
            }
            default:
                return false;
        }
        part_a = part_a->header.next;
        part_b = part_b->header.next;
    }
    // Any residual part is a mismatch
    if (part_a || part_b) {
        return false;
    }
    return true;
}

#endif  // C_EVENTENGINE_TOPIC_H