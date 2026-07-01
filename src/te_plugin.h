/* ============================================================================
 *  te_plugin.h — TuningEditor plugin ABI (detection + checksum)
 * ----------------------------------------------------------------------------
 *  This header is the COMPLETE bridge between the TuningEditor
 *  host and a plugin DLL.  It is the only file a plugin author
 *  needs to compile against.
 *
 *  Design rules (do not break — they are what make the ABI stable):
 *    - Pure C ABI.  Only fixed-width integers, C enums (32-bit), pointers,
 *      NUL-terminated UTF-8 `const char*`, and (ptr,len) byte ranges cross the
 *      boundary.  No C++ types, no STL, no Qt — a plugin may be built with any
 *      toolchain and survives host Qt/compiler upgrades.
 *    - Ownership is explicit (see "Memory ownership" below).
 *    - Structs are append-only across MINOR versions; field meaning never
 *      changes.  Layout-breaking changes bump TE_PLUGIN_ABI_MAJOR.
 *
 *  Scope: integrity checksum identification and correction (ex. CRC32/ADD32/ADD16)
 *  plus ECU identification.
 * ============================================================================
 */
#ifndef TE_PLUGIN_H
#define TE_PLUGIN_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Export / import decoration ------------------------------------------ */
#if defined(_WIN32)
#  define TE_PLUGIN_EXPORT __declspec(dllexport)
#  define TE_PLUGIN_CALL   __cdecl
#else
#  define TE_PLUGIN_EXPORT __attribute__((visibility("default")))
#  define TE_PLUGIN_CALL
#endif

/* ---- ABI version ---------------------------------------------------------
 *  The host refuses to load a plugin whose MAJOR differs from its own.
 *  MINOR may differ: a newer host can use an older plugin and vice-versa,
 *  since structs only grow at the end.
 */
/* v2: TEEcuIdentity fields renamed to ecu* (and model/processor dropped) to
 *     match the TuningEditor "Ecu*" properties.  Layout-breaking -> MAJOR bump. */
#define TE_PLUGIN_ABI_MAJOR  2u
#define TE_PLUGIN_ABI_MINOR  0u

/* ============================================================================
 *  Enumerations  (all enums are 32-bit; fields that carry them are int-sized)
 * ============================================================================
 */

/* Capabilities a plugin advertises (bitmask). A single DLL may do both. */
typedef enum {
    TE_CAP_NONE     = 0,
    TE_CAP_DETECT   = 1u << 0,   /* implements te_analyze identity output      */
    TE_CAP_CHECKSUM = 1u << 1,   /* implements te_analyze CS output + te_correct*/
    TE_CAP_CONFIGURE= 1u << 2    /* implements te_plugin_configure (optional)  */
} TECapability;

/* Return value of te_plugin_configure. */
typedef enum {
    TE_CONFIG_ERROR     = -1,   /* configuration failed                          */
    TE_CONFIG_UNCHANGED = 0,    /* dialog cancelled or no change                 */
    TE_CONFIG_CHANGED   = 1     /* settings changed → host invalidates caches    */
} TEConfigResult;

/* Host's normalized guess of a section's purpose, derived from its function
 * string.  The plugin may trust this OR re-derive from `function` itself
 * (the EDC17 plugin substring-matches processor/flash/eeprom on `function`). */
typedef enum {
    TE_ROLE_UNKNOWN        = 0,
    TE_ROLE_PROCESSOR      = 1,  /* internal/program flash (PFLASH)            */
    TE_ROLE_FLASH          = 2,  /* calibration flash                         */
    TE_ROLE_EXTERNAL_FLASH = 3,  /* external/extension flash                  */
    TE_ROLE_EEPROM         = 4,  /* data/EEPROM-emulation (DFLASH)            */
    TE_ROLE_OTHER          = 5
} TESectionRole;

/* Byte order of a section's word data. */
typedef enum {
    TE_BO_LITTLE          = 0,
    TE_BO_BIG             = 1,
    TE_BO_LITTLE_WORDSWAP = 2    /* 32-bit little, word-swapped (TriCore)      */
} TEByteOrder;

/* Checksum algorithm.  Values match the Bosch CS-table algo field so a plugin
 * can store them verbatim.  This enum is only an advisory "kind" hint: the
 * authoritative, human-readable label is TEChecksumEntry.algo_name, which the
 * host displays.  A plugin for an algorithm not listed here sets
 * algo = TE_ALGO_OTHER and provides the name in algo_name. */
typedef enum {
    TE_ALGO_UNKNOWN  = -1,
    TE_ALGO_CRC32    = 0x00,     /* reflected CRC32, poly 0xEDB88320           */
    TE_ALGO_ADD32    = 0x01,     /* 32-bit little-endian dword sum             */
    TE_ALGO_CRC32IFX = 0x02,     /* Infineon HW CRC variant — not supported    */
    TE_ALGO_ADD16    = 0x10,     /* 16-bit word sum                           */
    TE_ALGO_OTHER    = 0xFF      /* any other algorithm — see algo_name        */
} TEChecksumAlgo;

/* Validity of one checksum entry as last computed. */
typedef enum {
    TE_CS_UNKNOWN     = 0,
    TE_CS_VALID       = 1,
    TE_CS_INVALID     = 2,
    TE_CS_UNSUPPORTED = 3        /* recognized but algorithm not handled       */
} TEChecksumStatus;

/* Status codes returned in result structs. */
typedef enum {
    TE_OK                 = 0,
    TE_ERR_NOT_RECOGNIZED = -1,  /* input is not this plugin's ECU family      */
    TE_ERR_BAD_INPUT      = -2,  /* null/short buffers, abi mismatch, etc.     */
    TE_ERR_NO_SECTIONS    = -3,  /* nothing relevant to scan                   */
    TE_ERR_INTERNAL       = -4,
    TE_ERR_UNSUPPORTED    = -5
} TEStatus;

/* Flags on a checksum entry (mirrors Bosch dFlags — which checks the ECU
 * actually enforces).  Informational; lets the host show enforced vs not. */
typedef enum {
    TE_CSFLAG_NONE          = 0,
    TE_CSFLAG_EMPTY_ALLOWED  = 1u << 0,
    TE_CSFLAG_CHECK_POWERON  = 1u << 1,
    TE_CSFLAG_CHECK_RUNTIME  = 1u << 2,
    TE_CSFLAG_CONT_ON_ERROR  = 1u << 3,
    TE_CSFLAG_CHECK_IN_SB    = 1u << 4
} TEChecksumFlags;

/* Flags for te_correct. */
typedef enum {
    TE_CORRECT_NONE    = 0,
    TE_CORRECT_DRY_RUN = 1u << 0 /* compute the change report but DO NOT write  */
} TECorrectFlags;

/* ============================================================================
 *  Plugin descriptor  (returned by te_plugin_describe)
 * ============================================================================
 */
typedef struct {
    uint32_t            abi_major;     /* must equal TE_PLUGIN_ABI_MAJOR        */
    uint32_t            abi_minor;
    const char         *id;            /* stable short id, e.g. "edc17"         */
    const char         *name;          /* display name                         */
    const char         *vendor;
    const char         *version;       /* plugin's own version string          */
    uint32_t            capabilities;  /* TECapability bitmask                  */
    const char *const  *ecu_tags;      /* NULL-terminated family tags, may be 0 */
} TEPluginDescriptor;

/* ============================================================================
 *  Input: sections
 * ----------------------------------------------------------------------------
 *  The host gathers every relevant collection file-section and passes them
 *  together (a checksum may reference more than one).  Both the REFERENCE
 *  version (for layout/identification) and the ACTIVE version (the working
 *  data) are supplied.  ref_* may be NULL/0 when no separate reference exists.
 * ============================================================================
 */

/* Read-only section view (for te_analyze). */
typedef struct {
    uint32_t       section_index;  /* collection file-section index            */
    const char    *function;       /* raw FunctionName, UTF-8 (may be NULL)     */
    TESectionRole  role_hint;
    uint64_t       base_address;   /* virtual base of this section (e.g. 0x8…)  */
    TEByteOrder    byte_order;
    const uint8_t *ref_data;       /* reference-version bytes (may be NULL)     */
    size_t         ref_len;
    const uint8_t *active_data;    /* active-version bytes                      */
    size_t         active_len;
} TESection;

/* Writable section view (for te_correct): active_data is a host-owned mutable
 * COPY the plugin corrects in place.  The host performs verify-then-commit. */
typedef struct {
    uint32_t       section_index;
    const char    *function;
    TESectionRole  role_hint;
    uint64_t       base_address;
    TEByteOrder    byte_order;
    const uint8_t *ref_data;       /* reference stays read-only                 */
    size_t         ref_len;
    uint8_t       *active_data;    /* MUTABLE — plugin writes corrections here   */
    size_t         active_len;
} TEMutableSection;

/* Input to te_analyze. */
typedef struct {
    uint32_t          abi_major;    /* host's ABI major (sanity check)          */
    uint32_t          language;     /* optional UI language hint                */
    const TESection  *sections;
    uint32_t          section_count;
} TEAnalyzeInput;

/* ============================================================================
 *  Output: analysis
 * ============================================================================
 */

/* ECU identity (detection).  Any field may be NULL.  Extensible at the end.
 * Field names mirror the TuningEditor collection "Ecu*" properties so the host
 * maps plugin identity -> collection fields 1:1. */
typedef struct {
    const char *ecuProducer;               /* ECU maker,          e.g. "Bosch"       */
    const char *ecuBuild;                  /* ECU build/variant,  e.g. "EDC17_C46"   */
    const char *ecuProdNr;                 /* hardware/production number              */
    const char *ecuStgNr;                  /* ECU part number (Steuergeraet-Nr.)      */
    const char *ecuSoftwareVersion;        /* full software number, e.g. "1037516642" */
    const char *ecuSoftwareVersionVersion; /* software dataset/version code           */
} TEEcuIdentity;

/* Heuristic verdict on whether the detected/reference buffer is a pristine
 * original or appears modified from stock (e.g. an erased InfoBlock
 * signature).  Advisory only — never definitive. */
typedef enum {
    TE_ORIG_UNKNOWN  = 0,   /* cannot determine (e.g. ECU carries no signature) */
    TE_ORIG_ORIGINAL = 1,   /* signature present/intact → appears original       */
    TE_ORIG_MODIFIED = 2    /* signature erased/blank → likely modified-from-stock*/
} TEOriginality;

/* One Bosch InfoBlock (or equivalent structural block). */
typedef struct {
    uint32_t       section_index; /* which section it lives in                 */
    uint32_t       block_id;      /* raw block identifier (dBlkID)             */
    uint32_t       block_type;    /* low byte / SUBID (0x40=ASW0, 0x60=DS0, …) */
    const char    *name;          /* "ASW0", "DS0", "EEC", …                   */
    TESectionRole  role;
    uint32_t       otp;           /* 1 if One-Time-Programmable flag set        */
    uint64_t       start_addr;    /* virtual                                    */
    uint64_t       end_addr;      /* virtual, inclusive                         */
    uint64_t       start_off;     /* file offset within the section            */
    uint64_t       end_off;
    uint32_t       self_checksum;        /* block's own integrity word          */
    uint32_t       self_checksum_adjust; /* its compensation word               */
} TEBlock;

/* One checksum entry. region_*_off / store_offset are file offsets within the
 * owning section, so the host can both display and write without re-deriving. */
typedef struct {
    uint32_t          cs_id;            /* stable id, used by TESelection        */
    uint32_t          section_index;
    uint32_t          block_index;      /* index into TEAnalysisResult.blocks    */
    TEChecksumAlgo    algo;
    uint64_t          region_start_addr;/* virtual                              */
    uint64_t          region_end_addr;  /* virtual, inclusive                   */
    uint64_t          region_start_off; /* file offset                          */
    uint64_t          region_end_off;
    uint32_t          init_value;       /* checksum seed (e.g. 0xFADECAFE)       */
    uint32_t          stored_value;     /* value as stored in the binary         */
    uint32_t          computed_value;   /* value computed over current bytes     */
    TEChecksumStatus  status;
    uint32_t          flags;            /* TEChecksumFlags                       */
    uint64_t          store_offset;     /* file offset of the stored value /     */
                                        /* compensation word (write-back target) */
    /* Generic algorithm description (any ECU/plugin).  algo_name is the
     * authoritative display label; the host shows it in preference to the
     * `algo` enum.  notes is free-form (e.g. enforced-at flags, polynomial).
     * value_bits is the checksum width (8/16/32); 0 means "treat as 32". */
    const char       *algo_name;
    const char       *notes;
    uint32_t          value_bits;
} TEChecksumEntry;

/* Result of te_analyze.  Arrays are owned by the plugin; free with
 * te_free_analysis.  No fingerprint is returned: staleness is computed by the
 * HOST by hashing the reported regions, so it needs no plugin to check it. */
typedef struct {
    TEStatus               status;
    const char            *message;       /* optional human-readable note        */
    TEEcuIdentity          identity;
    const TEBlock         *blocks;
    uint32_t               block_count;
    const TEChecksumEntry *checksums;
    uint32_t               checksum_count;
    /* Whether the buffer detection was anchored on (the reference version, when
     * supplied) appears to be a pristine original, judged from integrity
     * signals such as an InfoBlock signature.  Advisory/heuristic.  When a
     * note is provided it explains the verdict (host owns no string). */
    int                    reference_originality;  /* TEOriginality */
    const char            *reference_note;
} TEAnalysisResult;

/* ============================================================================
 *  Input/Output: correction
 * ============================================================================
 */

/* Which checksum entries to correct. cs_ids==NULL (count 0) means "all that
 * this plugin supports".  Ids refer to TEChecksumEntry.cs_id from a prior
 * te_analyze over the same data. */
typedef struct {
    const uint32_t *cs_ids;
    uint32_t        cs_id_count;
} TESelection;

typedef struct {
    uint32_t           abi_major;     /* host's ABI major (sanity check)        */
    uint32_t           language;      /* optional UI language hint              */
    uint32_t           flags;         /* TECorrectFlags                         */
    TEMutableSection  *sections;      /* mutable active copies                  */
    uint32_t           section_count;
    TESelection        selection;
} TECorrectInput;

/* One correction applied (or attempted). */
typedef struct {
    uint32_t          cs_id;
    uint32_t          section_index;
    uint64_t          store_offset;
    uint32_t          old_value;
    uint32_t          new_value;
    TEChecksumStatus  result;        /* VALID if corrected; UNSUPPORTED if skipped */
} TECorrectionChange;

/* Result of te_correct.  Corrected bytes are written into the input's
 * TEMutableSection.active_data buffers (unless TE_CORRECT_DRY_RUN).  The
 * report array is owned by the plugin; free with te_free_correction. */
typedef struct {
    TEStatus                  status;
    const char               *message;
    const TECorrectionChange *changes;
    uint32_t                  change_count;
    uint32_t                  corrected_count;
    uint32_t                  skipped_count;  /* unsupported/declined (e.g. CRC32IFX) */
} TECorrectionResult;

/* ============================================================================
 *  Exported entry points  (every plugin MUST export all of these)
 * ----------------------------------------------------------------------------
 *  Memory ownership:
 *    - The HOST owns every input buffer and every input struct; the plugin
 *      must not retain pointers past the call or free them.
 *    - The PLUGIN allocates each result struct and all arrays/strings it
 *      points to, and frees them in the matching te_free_* call (so allocation
 *      and release happen inside the same module/allocator).
 *    - te_correct writes corrected bytes into the caller-provided mutable
 *      active_data buffers; it does not reallocate them.
 *  Threading: calls are not required to be reentrant; the host serializes
 *  per-plugin calls.
 * ============================================================================
 */

/* Returns TE_PLUGIN_ABI_MAJOR the plugin was built against. */
TE_PLUGIN_EXPORT uint32_t TE_PLUGIN_CALL te_plugin_abi_version(void);

/* Returns a pointer to a static (plugin-lifetime) descriptor. Never freed. */
TE_PLUGIN_EXPORT const TEPluginDescriptor* TE_PLUGIN_CALL te_plugin_describe(void);

/* Analyze (read-only): identify the ECU and enumerate blocks + checksums.
 * Returns NULL only on hard allocation failure; otherwise a result whose
 * .status carries TE_ERR_NOT_RECOGNIZED etc. */
TE_PLUGIN_EXPORT TEAnalysisResult* TE_PLUGIN_CALL te_analyze(const TEAnalyzeInput* input);

/* Release a TEAnalysisResult (NULL-safe). */
TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_analysis(TEAnalysisResult* result);

/* Correct selected checksums over the mutable active sections. */
TE_PLUGIN_EXPORT TECorrectionResult* TE_PLUGIN_CALL te_correct(TECorrectInput* input);

/* Release a TECorrectionResult (NULL-safe). */
TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_correction(TECorrectionResult* result);

/* Optional configuration entry point (present only if the descriptor advertises
 * TE_CAP_CONFIGURE).  The plugin draws its OWN native modal dialog, parented to
 * parent_native_handle (on Windows an HWND; pass to your dialog as the owner),
 * persists its own settings however it likes, and returns.  config_dir is a
 * host-suggested, already-created, UTF-8 directory the plugin MAY use for
 * storage (it may ignore it).  The plugin must NOT create a second Qt/QApplication
 * instance — use native UI only.  Return value is TEConfigResult. */
TE_PLUGIN_EXPORT int TE_PLUGIN_CALL te_plugin_configure(void* parent_native_handle,
                                                        const char* config_dir);

/* Function-pointer typedefs, for the host to resolve symbols dynamically. */
typedef uint32_t                  (TE_PLUGIN_CALL *te_plugin_abi_version_fn)(void);
typedef const TEPluginDescriptor* (TE_PLUGIN_CALL *te_plugin_describe_fn)(void);
typedef TEAnalysisResult*         (TE_PLUGIN_CALL *te_analyze_fn)(const TEAnalyzeInput*);
typedef void                      (TE_PLUGIN_CALL *te_free_analysis_fn)(TEAnalysisResult*);
typedef TECorrectionResult*       (TE_PLUGIN_CALL *te_correct_fn)(TECorrectInput*);
typedef void                      (TE_PLUGIN_CALL *te_free_correction_fn)(TECorrectionResult*);
typedef int                       (TE_PLUGIN_CALL *te_plugin_configure_fn)(void*, const char*);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* TE_PLUGIN_H */
