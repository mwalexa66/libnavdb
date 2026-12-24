{===============================================================================
  libnavdb.pas - Delphi & Free Pascal Import Wrapper for libnavdb

  - Compatible with Embarcadero Delphi (Win32 / Win64) and Free Pascal (FPC).
  - Depends on libdglib.pas (for Psbuf, Pdigraph, Pmultimap, Pparray,
    Pdg_filemap, pcwchar, size_t, cint, cuint, cdouble, and sbuf_cstr).
  - Uses strict C ABI record alignment (ALIGN 8 / PACKRECORDS C) and
    32-bit C enums (MINENUMSIZE 4).
  - Call navdb_shutdown before dglib_shutdown at application exit.
===============================================================================}
unit libnavdb;

{$IFDEF FPC}
  {$MODE DELPHI}
  {$PACKRECORDS C}
{$ELSE}
  {$ALIGN 8}
{$ENDIF}
{$MINENUMSIZE 4}
{$POINTERMATH OFF}

interface

uses
{$IFDEF FPC}
  SysUtils,
{$ELSE}
  {$IF CompilerVersion >= 23.0}
  System.SysUtils,
  {$ELSE}
  SysUtils,
  {$IFEND}
{$ENDIF}
  libdglib;

const
{$IFDEF MSWINDOWS}
  LIBNAVDB_DLL = 'libnavdb.dll';
{$ELSE}
  {$IFDEF DARWIN}
  LIBNAVDB_DLL = 'libnavdb.dylib';
  {$ELSE}
  LIBNAVDB_DLL = 'libnavdb.so';
  {$ENDIF}
{$ENDIF}

  { Status and error codes (libnavdb.h) }
  NAVDB_OK          =  0;
  NAVDB_ERR_INVALID = -1;
  NAVDB_ERR_IO      = -2;
  NAVDB_ERR_NOMEM   = -3;
  NAVDB_ERR_FORMAT  = -4;

  { Fixed record field buffer sizes (navdb_core.h) }
  NAVDB_ID_MAX      = 16;
  NAVDB_NAME_MAX    = 64;
  NAVDB_REGION_MAX  = 8;

  { Navaid kind bitmask flags (navdb_core.h) }
  NAVDB_KIND_NONE   = $00;
  NAVDB_KIND_VOR    = $01;
  NAVDB_KIND_NDB    = $02;
  NAVDB_KIND_INT    = $04;
  NAVDB_KIND_APT    = $08;
  NAVDB_KIND_FIX    = $10;
  NAVDB_KIND_AWY    = $20;
  NAVDB_KIND_ALL    = $FF;

  { Airway altitude level & direction flags (navdb_awy.h) }
  NAVDB_AWY_LEVEL_LOW   = 1;
  NAVDB_AWY_LEVEL_HIGH  = 2;
  NAVDB_AWY_LEVEL_BOTH  = 3;
  NAVDB_AWY_DIR_BOTH    = 0;
  NAVDB_AWY_DIR_FWD     = 1;
  NAVDB_AWY_DIR_BWD     = 2;
  NAVDB_AWY_MATCH_TOL_M = 25000.0;

  { Airport & communication field buffer sizes (navdb_apt.h) }
  NAVDB_RWY_ID_MAX      = 12;
  NAVDB_COMM_TYPE_MAX   = 8;
  NAVDB_COMM_SVC_MAX    = 8;
  NAVDB_COMM_SECTOR_MAX = 8;

  { Terminal procedure buffer sizes, leg flags, segments & options (navdb_proc.h) }
  NAVDB_PROC_ID_MAX       = 24;
  NAVDB_PROC_RWY_LIST     = 96;
  NAVDB_PROC_TYPE_MAX     = 12;
  NAVDB_PROC_INSTR_MAX    = 24;

  NAVDB_LEG_HAS_COORDS    = $0001;
  NAVDB_LEG_FLYOVER       = $0002;
  NAVDB_LEG_ALT_AT        = $0004;
  NAVDB_LEG_ALT_ABOVE     = $0008;
  NAVDB_LEG_ALT_BELOW     = $0010;
  NAVDB_LEG_IAF           = $0020;
  NAVDB_LEG_FAF           = $0040;
  NAVDB_LEG_MAP           = $0080;
  NAVDB_LEG_MISSED        = $0100;
  NAVDB_LEG_VECTOR        = $0200;

  NAVDB_PROC_SEG_SID_RWY      = 1;
  NAVDB_PROC_SEG_SID_COMMON   = 2;
  NAVDB_PROC_SEG_SID_TRANS    = 3;
  NAVDB_PROC_SEG_STAR_TRANS   = 4;
  NAVDB_PROC_SEG_STAR_COMMON  = 5;
  NAVDB_PROC_SEG_STAR_RWY     = 6;
  NAVDB_PROC_SEG_APP_TRANS    = 7;
  NAVDB_PROC_SEG_APP_FINAL    = 8;
  NAVDB_PROC_SEG_APP_MISSED   = 9;

  NAVDB_PROC_OPT_DEFAULT        = $0000;
  NAVDB_PROC_OPT_COORDS_ONLY    = $0001;
  NAVDB_PROC_OPT_RESOLVE_NODES  = $0002;
  NAVDB_PROC_OPT_INCLUDE_MISSED = $0004;
  NAVDB_PROC_OPT_NO_DEDUP       = $0008;

  { Minimum Sector Altitude constants & section codes (navdb_msa.h) }
  NAVDB_MSA_MAX_SECTORS = 3;
  NAVDB_MSA_DEFAULT_RAD = 25;
  NAVDB_MSA_SEC_ANY     = AnsiChar(#0);
  NAVDB_MSA_SEC_AIRPORT = AnsiChar('P');
  NAVDB_MSA_SEC_NAVAID  = AnsiChar('D');
  NAVDB_MSA_SEC_ENROUTE = AnsiChar('E');

  { Cycle module constants (navdb_cycle.h) }
  NAVDB_CYCLE_UNKNOWN = 'Unknown';

  { Flight plan error codes, phases, flags & defaults (navdb_fpl.h) }
  NAVDB_ERR_ROUTE_EMPTY   = -10;
  NAVDB_ERR_ROUTE_AIRPORT = -11;
  NAVDB_ERR_ROUTE_TOKEN   = -12;
  NAVDB_ERR_ROUTE_AIRWAY  = -13;
  NAVDB_ERR_ROUTE_PROC    = -14;
  NAVDB_ERR_ROUTE_TRACK   = -15;
  NAVDB_ERR_ROUTE_NO_PATH = -16;
  NAVDB_ERR_ROUTE_NET     = -17;

  NAVDB_TRACK_ID_MAX      = 16;
  NAVDB_TRACK_TMI_MAX     = 16;
  NAVDB_TRACK_ROUTE_MAX   = 256;
  NAVDB_DIAG_TOKEN_MAX    = 32;
  NAVDB_DIAG_MSG_MAX      = 128;

  NAVDB_NAT_DEFAULT_URL   = 'https://nms.aim.faa.gov/datanat/nat.json';
  NAVDB_NAT_JSON_URL      = 'https://api.flightplandatabase.com/nav/NATS';

  NAVDB_FPL_PHASE_DEP        = 1;
  NAVDB_FPL_PHASE_SID        = 2;
  NAVDB_FPL_PHASE_SID_TRANS  = 3;
  NAVDB_FPL_PHASE_ENROUTE    = 4;
  NAVDB_FPL_PHASE_OCEANIC    = 5;
  NAVDB_FPL_PHASE_STAR_TRANS = 6;
  NAVDB_FPL_PHASE_STAR       = 7;
  NAVDB_FPL_PHASE_APP_TRANS  = 8;
  NAVDB_FPL_PHASE_APP_FINAL  = 9;
  NAVDB_FPL_PHASE_APP_MISSED = 10;
  NAVDB_FPL_PHASE_DEST       = 11;

  NAVDB_FPL_LEG_DIRECT       = $0400;
  NAVDB_FPL_LEG_AIRWAY       = $0800;
  NAVDB_FPL_LEG_OCEANIC      = $1000;
  NAVDB_FPL_LEG_COORD        = $2000;
  NAVDB_FPL_LEG_STEP_CHANGE  = $4000;
  NAVDB_FPL_LEG_MSA_CONFLICT = $8000;
  NAVDB_FPL_LEG_SYNTHETIC    = $10000;

  NAVDB_FPL_FLAG_IFR         = $01;
  NAVDB_FPL_FLAG_AUTOROUTED  = $02;
  NAVDB_FPL_FLAG_HAS_SID     = $04;
  NAVDB_FPL_FLAG_HAS_STAR    = $08;
  NAVDB_FPL_FLAG_HAS_APP     = $10;
  NAVDB_FPL_FLAG_HAS_OCEANIC = $20;
  NAVDB_FPL_FLAG_MSA_WARNING = $40;

  NAVDB_FPL_OPT_DEFAULT        = $00;
  NAVDB_FPL_OPT_FETCH_NAT      = $01;
  NAVDB_FPL_OPT_FETCH_PACOT    = $02;
  NAVDB_FPL_OPT_INCLUDE_MISSED = $04;
  NAVDB_FPL_OPT_IGNORE_AWY_DIR = $08;

  NAVDB_AUTO_OPT_USE_SID            = $01;
  NAVDB_AUTO_OPT_USE_STAR           = $02;
  NAVDB_AUTO_OPT_USE_APP            = $04;
  NAVDB_AUTO_OPT_RESPECT_MSA        = $08;
  NAVDB_AUTO_OPT_ALLOW_DCT_FALLBACK = $10;
  NAVDB_AUTO_OPT_USE_OCEANIC_TRACKS = $20;
  NAVDB_AUTO_OPT_INCLUDE_MISSED     = $40;
  NAVDB_AUTO_OPT_DEFAULT            = $1F;

type
  { Lightweight unified digraph vertex payload (navdb_core.h) }
  Pnavdb_node = ^navdb_node;
  PPnavdb_node = ^Pnavdb_node;
  navdb_node = record
    lat: cdouble;
    lon: cdouble;
    file_offset: size_t;
    line_len: size_t;
    kind: cuint;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
  end;

  { 1-/2-char prefix anchor stored in navdb multimap indexes (navdb_core.h) }
  Pnavdb_prefix_anchor = ^navdb_prefix_anchor;
  navdb_prefix_anchor = record
    list: Pparray;
    start_index: size_t;
    count: size_t;
    file_offset: size_t;
    kind: cuint;
  end;

  { Full VOR / NDB record decoded on demand from dg_filemap (navdb_navaid.h) }
  Pnavdb_navaid = ^navdb_navaid;
  navdb_navaid = record
    lat: cdouble;
    lon: cdouble;
    freq: cdouble;
    alt: cdouble;
    kind: cuint;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    region: array[0..NAVDB_REGION_MAX - 1] of AnsiChar;
    name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  { Full intersection / fix record decoded on demand from dg_filemap (navdb_int.h) }
  Pnavdb_intersection = ^navdb_intersection;
  navdb_intersection = record
    lat: cdouble;
    lon: cdouble;
    kind: cuint;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    region: array[0..NAVDB_REGION_MAX - 1] of AnsiChar;
    name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  { Single runway end decoded on demand from apts.txt (navdb_apt.h) }
  Pnavdb_runway = ^navdb_runway;
  navdb_runway = record
    lat: cdouble;
    lon: cdouble;
    ils_freq: cdouble;
    length_ft: cint;
    heading: cint;
    has_ils: cint;
    id: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
  end;

  { Full airport header decoded on demand from apts.txt (navdb_apt.h) }
  Pnavdb_airport = ^navdb_airport;
  navdb_airport = record
    lat: cdouble;
    lon: cdouble;
    file_offset: size_t;
    line_len: size_t;
    runway_count: size_t;
    elevation_ft: cint;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  { Contiguous comm byte-range value stored in aptcomms multimap (navdb_apt.h) }
  Pnavdb_comm_block = ^navdb_comm_block;
  navdb_comm_block = record
    file_offset: size_t;
    block_len: size_t;
    count: size_t;
  end;

  { Single airport comm record decoded on demand from aptcomms.txt (navdb_apt.h) }
  Pnavdb_apt_comm = ^navdb_apt_comm;
  navdb_apt_comm = record
    freq: cdouble;
    lat: cdouble;
    lon: cdouble;
    mag_var: cdouble;
    file_offset: size_t;
    line_len: size_t;
    icao: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    comm_type: array[0..NAVDB_COMM_TYPE_MAX - 1] of AnsiChar;
    service: array[0..NAVDB_COMM_SVC_MAX - 1] of AnsiChar;
    sector: array[0..NAVDB_COMM_SECTOR_MAX - 1] of AnsiChar;
  end;

  { Byte-span descriptor stored in SID/STAR/Approach multimaps (navdb_proc.h) }
  Pnavdb_proc_block = ^navdb_proc_block;
  navdb_proc_block = record
    file_offset: size_t;
    block_len: size_t;
  end;

  { Summary metadata for one SID or STAR (navdb_proc.h) }
  Pnavdb_proc_info = ^navdb_proc_info;
  navdb_proc_info = record
    name: array[0..NAVDB_PROC_ID_MAX - 1] of AnsiChar;
    runways: array[0..NAVDB_PROC_RWY_LIST - 1] of AnsiChar;
  end;

  { Summary metadata for one runway approach (navdb_proc.h) }
  Pnavdb_app_info = ^navdb_app_info;
  navdb_app_info = record
    trans_count: size_t;
    runway: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
    app_type: array[0..NAVDB_PROC_TYPE_MAX - 1] of AnsiChar;
  end;

  { Transition identifier (navdb_proc.h) }
  Pnavdb_proc_trans = ^navdb_proc_trans;
  navdb_proc_trans = record
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
  end;

  { Single decoded procedure leg (navdb_proc.h) }
  Pnavdb_proc_leg = ^navdb_proc_leg;
  navdb_proc_leg = record
    lat: cdouble;
    lon: cdouble;
    navaid_freq: cdouble;
    node: Pnavdb_node;
    alt_ft: cint;
    flags: cuint;
    segment: cuint;
    wpt_id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    proc_id: array[0..NAVDB_PROC_ID_MAX - 1] of AnsiChar;
    trans_id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    runway: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
    instr: array[0..NAVDB_PROC_INSTR_MAX - 1] of AnsiChar;
  end;

  { Contiguous MSA byte-range descriptor in MSA multimap (navdb_msa.h) }
  Pnavdb_msa_block = ^navdb_msa_block;
  navdb_msa_block = record
    file_offset: size_t;
    block_len: size_t;
    count: size_t;
  end;

  { Single clockwise inbound-bearing MSA sector (navdb_msa.h) }
  Pnavdb_msa_sector = ^navdb_msa_sector;
  navdb_msa_sector = record
    bearing_from: cint;
    bearing_to: cint;
    alt_ft: cint;
  end;

  { Full Minimum Sector Altitude record decoded on demand from msa.txt (navdb_msa.h) }
  Pnavdb_msa = ^navdb_msa;
  navdb_msa = record
    file_offset: size_t;
    line_len: size_t;
    radius_nm: cint;
    min_alt_ft: cint;
    max_alt_ft: cint;
    sector_count: cuint;
    sectors: array[0..NAVDB_MSA_MAX_SECTORS - 1] of navdb_msa_sector;
    center_id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    section: AnsiChar;
    reserved: array[0..2] of AnsiChar;
  end;

  { Flight plan leg, alternate, plan, options & oceanic track types (navdb_fpl.h) }
  PNavdbStrArray = ^PAnsiChar;

  Pnavdb_fpl_leg = ^navdb_fpl_leg;
  navdb_fpl_leg = record
    lat: cdouble;
    lon: cdouble;
    elevation_m: cdouble;
    dist_nm: cdouble;
    cum_dist_nm: cdouble;
    true_track: cdouble;
    mag_track: cdouble;
    mag_var: cdouble;
    freq: cdouble;
    node: Pnavdb_node;
    user_data: Pointer;
    planned_alt_ft: cint;
    alt_constraint_ft: cint;
    msa_ft: cint;
    planned_speed: cint;
    kind: cuint;
    phase: cuint;
    flags: cuint;
    seq: cuint;
    speed_unit: AnsiChar;
    reserved: array[0..2] of AnsiChar;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    region: array[0..NAVDB_REGION_MAX - 1] of AnsiChar;
    via: array[0..NAVDB_PROC_ID_MAX - 1] of AnsiChar;
    trans_id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    runway: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
    instr: array[0..NAVDB_PROC_INSTR_MAX - 1] of AnsiChar;
    name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  Pnavdb_fpl_alt = ^navdb_fpl_alt;
  navdb_fpl_alt = record
    lat: cdouble;
    lon: cdouble;
    elevation_m: cdouble;
    dist_from_dest_nm: cdouble;
    node: Pnavdb_node;
    icao: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  Pnavdb_fpl = ^navdb_fpl;
  navdb_fpl = record
    total_dist_nm: cdouble;
    dep_elev_m: cdouble;
    dest_elev_m: cdouble;
    legs: Pparray;
    alternates: Pparray;
    cruise_alt_ft: cint;
    cruise_speed: cint;
    max_msa_ft: cint;
    flags: cuint;
    cruise_speed_unit: AnsiChar;
    reserved: array[0..2] of AnsiChar;
    dep_icao: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    dep_rwy: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
    sid_id: array[0..NAVDB_PROC_ID_MAX - 1] of AnsiChar;
    sid_trans: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    dest_icao: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    dest_rwy: array[0..NAVDB_RWY_ID_MAX - 1] of AnsiChar;
    star_id: array[0..NAVDB_PROC_ID_MAX - 1] of AnsiChar;
    star_trans: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    app_type: array[0..NAVDB_PROC_TYPE_MAX - 1] of AnsiChar;
    app_trans: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    altn_icao: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
    dep_name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
    dest_name: array[0..NAVDB_NAME_MAX - 1] of AnsiChar;
  end;

  Pnavdb_fpl_diag = ^navdb_fpl_diag;
  navdb_fpl_diag = record
    token_index: size_t;
    error_code: cint;
    bad_token: array[0..NAVDB_DIAG_TOKEN_MAX - 1] of AnsiChar;
    message: array[0..NAVDB_DIAG_MSG_MAX - 1] of AnsiChar;
  end;

  navdb_fpl_token_cb = procedure(token: PAnsiChar; token_index: size_t; user_ctx: Pointer); cdecl;
  navdb_fpl_progress_cb = procedure(stage: PAnsiChar; user_ctx: Pointer); cdecl;
  navdb_fpl_leg_cb = procedure(leg: Pnavdb_fpl_leg; leg_index: size_t; user_ctx: Pointer); cdecl;

  Pnavdb_fpl_parse_opts = ^navdb_fpl_parse_opts;
  navdb_fpl_parse_opts = record
    dep_rwy: PAnsiChar;
    dest_rwy: PAnsiChar;
    dest_app: PAnsiChar;
    dest_app_trans: PAnsiChar;
    nat_url: PAnsiChar;
    pacot_url: PAnsiChar;
    on_token: navdb_fpl_token_cb;
    on_leg_found: navdb_fpl_leg_cb;
    user_ctx: Pointer;
    flags: cuint;
  end;

  Pnavdb_autoroute_opts = ^navdb_autoroute_opts;
  navdb_autoroute_opts = record
    dep_icao: PAnsiChar;
    dest_icao: PAnsiChar;
    dep_rwy: PAnsiChar;
    dest_rwy: PAnsiChar;
    dest_app: PAnsiChar;
    altn_icao: PAnsiChar;
    via_fixes: PNavdbStrArray;
    via_count: size_t;
    nat_url: PAnsiChar;
    pacot_url: PAnsiChar;
    on_progress: navdb_fpl_progress_cb;
    on_leg_found: navdb_fpl_leg_cb;
    user_ctx: Pointer;
    cruise_alt_ft: cint;
    cruise_speed: cint;
    flags: cuint;
    cruise_speed_unit: AnsiChar;
    reserved: array[0..2] of AnsiChar;
  end;

  Pnavdb_oceanic_track = ^navdb_oceanic_track;
  navdb_oceanic_track = record
    min_fl: cint;
    max_fl: cint;
    id: array[0..NAVDB_TRACK_ID_MAX - 1] of AnsiChar;
    tmi: array[0..NAVDB_TRACK_TMI_MAX - 1] of AnsiChar;
    route_str: array[0..NAVDB_TRACK_ROUTE_MAX - 1] of AnsiChar;
    kind: AnsiChar;
    direction: AnsiChar;
    reserved: array[0..1] of AnsiChar;
  end;

  { Airway header indexed in local and global multimaps (navdb_awy.h) }
  Pnavdb_airway = ^navdb_airway;
  navdb_airway = record
    node: navdb_node;
    wpt_count: size_t;
    edge_count: size_t;
    level_mask: cuint;
  end;

  { Directed digraph edge payload for one airway leg (navdb_awy.h) }
  Pnavdb_awy_edge = ^navdb_awy_edge;
  navdb_awy_edge = record
    file_offset: size_t;
    line_len: size_t;
    awy_index: cuint;
    seq: Word;
    level: Byte;
    dir: Byte;
    awy_id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
  end;

  { Single airway waypoint decoded on demand from dg_filemap (navdb_awy.h) }
  Pnavdb_awy_wpt = ^navdb_awy_wpt;
  navdb_awy_wpt = record
    lat: cdouble;
    lon: cdouble;
    node: Pnavdb_node;
    seq: Word;
    level: Byte;
    dir: Byte;
    id: array[0..NAVDB_ID_MAX - 1] of AnsiChar;
  end;

  { Reentrant node visitor callback (navdb_core.h) }
  navdb_visit_fn = function(node: Pnavdb_node; user_ctx: Pointer): cint; cdecl;

  { Callback fired after a new node is linked in digraph & indexed in multimaps (navdb_core.h) }
  navdb_node_added_cb = procedure(node: Pointer; user_ctx: Pointer); cdecl;

  { Callback fired after an airway segment is linked as a digraph edge (navdb_core.h) }
  navdb_edge_added_cb = procedure(edge: Pointer; from_node: Pointer; to_node: Pointer; user_ctx: Pointer); cdecl;

{ ============================================================================
  Library Metadata & Global Shutdown (version.h)
  ============================================================================ }
function libnavdb_getversion(buff: PAnsiChar): PAnsiChar; cdecl; external LIBNAVDB_DLL name 'libnavdb_getversion';
function libnavdb_getname(buff: PAnsiChar): PAnsiChar; cdecl; external LIBNAVDB_DLL name 'libnavdb_getname';
function libnavdb_getdescription(buff: PAnsiChar): PAnsiChar; cdecl; external LIBNAVDB_DLL name 'libnavdb_getdescription';
procedure navdb_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_shutdown';

{ ============================================================================
  AIRAC Cycle Metadata Parser (navdb_cycle.h)
  ============================================================================ }
function navdb_cycle_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_cycle_load_from_file';
function navdb_cycle_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_cycle_load_from_file_w';
function navdb_cycle_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_cycle_load_from_mem';
function navdb_get_cycle: Psbuf; cdecl; external LIBNAVDB_DLL name 'navdb_get_cycle';
function navdb_get_version: Psbuf; cdecl; external LIBNAVDB_DLL name 'navdb_get_version';
function navdb_get_validity: Psbuf; cdecl; external LIBNAVDB_DLL name 'navdb_get_validity';
procedure navdb_cycle_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_cycle_shutdown';

{ ============================================================================
  Shared Digraph & Global Multimap Indexer (navdb_core.h)
  ============================================================================ }
function navdb_get_graph: Pdigraph; cdecl; external LIBNAVDB_DLL name 'navdb_get_graph';
function navdb_get_global_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_get_global_index';
function navdb_index_create: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_index_create';
function navdb_mm_val_anchor(mm_val: Pointer): Pnavdb_prefix_anchor; cdecl; external LIBNAVDB_DLL name 'navdb_mm_val_anchor';
function navdb_global_node_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_node_count';
function navdb_global_key_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_key_count';
function navdb_global_anchor_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_anchor_count';
function navdb_graph_add_node(kind: cuint; id: PAnsiChar; lat: cdouble; lon: cdouble; file_offset: size_t; line_len: size_t): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_graph_add_node';
function navdb_index_build_prefixes(cat_idx: Pmultimap; kind: cuint; sorted_list: Pparray; register_global: cint): cint; cdecl; external LIBNAVDB_DLL name 'navdb_index_build_prefixes';
function navdb_global_unregister_kind(kind_mask: cuint): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_unregister_kind';
function navdb_graph_remove_kind(kind_mask: cuint): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_graph_remove_kind';
function navdb_graph_add_edge_fast(from_node: Pnavdb_node; to_node: Pnavdb_node; weight: cdouble; edata: Pointer): Pointer; cdecl; external LIBNAVDB_DLL name 'navdb_graph_add_edge_fast';
function navdb_graph_clear_edges: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_graph_clear_edges';
function navdb_index_find(idx: Pmultimap; id: PAnsiChar; exact_match: cint; kind_mask: cuint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_index_find';
function navdb_index_search(idx: Pmultimap; id: PAnsiChar; exact_match: cint; kind_mask: cuint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_index_search';
function navdb_index_find_nearest(idx: Pmultimap; id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; kind_mask: cuint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_index_find_nearest';
function navdb_global_find(id: PAnsiChar; exact_match: cint; kind_mask: cuint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_find';
function navdb_global_search(id: PAnsiChar; exact_match: cint; kind_mask: cuint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_global_search';
function navdb_global_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; kind_mask: cuint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_global_find_nearest';
procedure navdb_set_node_added_cb(cb: navdb_node_added_cb; user_ctx: Pointer); cdecl; external LIBNAVDB_DLL name 'navdb_set_node_added_cb';
function navdb_get_node_added_cb(out_user_ctx: PPointer): navdb_node_added_cb; cdecl; external LIBNAVDB_DLL name 'navdb_get_node_added_cb';
procedure navdb_notify_node_added(node: Pointer); cdecl; external LIBNAVDB_DLL name 'navdb_notify_node_added';
procedure navdb_set_edge_added_cb(cb: navdb_edge_added_cb; user_ctx: Pointer); cdecl; external LIBNAVDB_DLL name 'navdb_set_edge_added_cb';
function navdb_get_edge_added_cb(out_user_ctx: PPointer): navdb_edge_added_cb; cdecl; external LIBNAVDB_DLL name 'navdb_get_edge_added_cb';
procedure navdb_notify_edge_added(edge: Pointer; from_node: Pointer; to_node: Pointer); cdecl; external LIBNAVDB_DLL name 'navdb_notify_edge_added';
function navdb_parse_double_c(str: PAnsiChar; len: size_t; out_val: pcdouble): cint; cdecl; external LIBNAVDB_DLL name 'navdb_parse_double_c';
procedure navdb_core_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_core_shutdown';

{ ============================================================================
  Memory-Mapped VOR & NDB Database Handler (navdb_navaid.h)
  ============================================================================ }
function navdb_nav_load_from_file(filename: PAnsiChar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_nav_load_from_file';
function navdb_nav_load_from_file_w(filename: pcwchar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_nav_load_from_file_w';
function navdb_nav_load_from_mem(buf: Pointer; len: size_t; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_nav_load_from_mem';
procedure navdb_nav_unload; cdecl; external LIBNAVDB_DLL name 'navdb_nav_unload';
function navdb_nav_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_nav_is_loaded';
function navdb_nav_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_nav_get_filemap';
function navdb_nav_read_record(node: Pnavdb_node; out_rec: Pnavdb_navaid): cint; cdecl; external LIBNAVDB_DLL name 'navdb_nav_read_record';
function navdb_vor_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_vor_get_index';
function navdb_ndb_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_get_index';
function navdb_vor_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_vor_count';
function navdb_vor_at(index: size_t): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_vor_at';
function navdb_vor_array: Pparray; cdecl; external LIBNAVDB_DLL name 'navdb_vor_array';
function navdb_ndb_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_count';
function navdb_ndb_at(index: size_t): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_at';
function navdb_ndb_array: Pparray; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_array';
function navdb_nav_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_nav_count';
function navdb_vor_find(id: PAnsiChar; exact_match: cint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_vor_find';
function navdb_vor_search(id: PAnsiChar; exact_match: cint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_vor_search';
function navdb_vor_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_vor_find_nearest';
function navdb_ndb_find(id: PAnsiChar; exact_match: cint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_find';
function navdb_ndb_search(id: PAnsiChar; exact_match: cint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_search';
function navdb_ndb_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_ndb_find_nearest';
function navdb_nav_find(id: PAnsiChar; exact_match: cint; wanted_flags: cuint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_nav_find';
function navdb_nav_search(id: PAnsiChar; exact_match: cint; wanted_flags: cuint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_nav_search';
function navdb_nav_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; wanted_flags: cuint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_nav_find_nearest';
procedure navdb_nav_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_nav_shutdown';

{ ============================================================================
  Memory-Mapped Intersections / Fixes Database Handler (navdb_int.h)
  ============================================================================ }
function navdb_int_load_from_file(filename: PAnsiChar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_int_load_from_file';
function navdb_int_load_from_file_w(filename: pcwchar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_int_load_from_file_w';
function navdb_int_load_from_mem(buf: Pointer; len: size_t; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_int_load_from_mem';
procedure navdb_int_unload; cdecl; external LIBNAVDB_DLL name 'navdb_int_unload';
function navdb_int_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_int_is_loaded';
function navdb_int_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_int_get_filemap';
function navdb_int_read_record(node: Pnavdb_node; out_rec: Pnavdb_intersection): cint; cdecl; external LIBNAVDB_DLL name 'navdb_int_read_record';
function navdb_int_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_int_get_index';
function navdb_int_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_int_count';
function navdb_int_at(index: size_t): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_int_at';
function navdb_int_array: Pparray; cdecl; external LIBNAVDB_DLL name 'navdb_int_array';
function navdb_int_find(id: PAnsiChar; exact_match: cint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_int_find';
function navdb_int_search(id: PAnsiChar; exact_match: cint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_int_search';
function navdb_int_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_int_find_nearest';
procedure navdb_int_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_int_shutdown';

{ ============================================================================
  Memory-Mapped Airways / ATS Routes Database Handler (navdb_awy.h)
  ============================================================================ }
function navdb_awy_resolve_waypoint(id: PAnsiChar; lat: cdouble; lon: cdouble; max_dist_m: cdouble; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_awy_resolve_waypoint';
function navdb_awy_load_from_file(filename: PAnsiChar; on_edge_added: navdb_edge_added_cb = nil; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_awy_load_from_file';
function navdb_awy_load_from_file_w(filename: pcwchar; on_edge_added: navdb_edge_added_cb = nil; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_awy_load_from_file_w';
function navdb_awy_load_from_mem(buf: Pointer; len: size_t; on_edge_added: navdb_edge_added_cb = nil; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_awy_load_from_mem';
procedure navdb_awy_unload; cdecl; external LIBNAVDB_DLL name 'navdb_awy_unload';
function navdb_awy_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_awy_is_loaded';
function navdb_awy_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_awy_get_filemap';
function navdb_awy_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_awy_get_index';
function navdb_awy_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_count';
function navdb_awy_at(index: size_t): Pnavdb_airway; cdecl; external LIBNAVDB_DLL name 'navdb_awy_at';
function navdb_awy_array: Pparray; cdecl; external LIBNAVDB_DLL name 'navdb_awy_array';
function navdb_awy_edge_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_edge_count';
function navdb_awy_fix_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_fix_count';
function navdb_awy_find(id: PAnsiChar; exact_match: cint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_find';
function navdb_awy_search(id: PAnsiChar; exact_match: cint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_search';
function navdb_awy_read_waypoints(awy_node: Pnavdb_node; out_wpts: Pnavdb_awy_wpt; max_wpts: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_read_waypoints';
function navdb_awy_get_segment(awy_id: PAnsiChar; from_id: PAnsiChar; to_id: PAnsiChar; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_awy_get_segment';
procedure navdb_awy_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_awy_shutdown';

{ ============================================================================
  Memory-Mapped Airports (apts.txt) & Comms (aptcomms.txt) Handler (navdb_apt.h)
  ============================================================================ }
function navdb_apt_load_from_file(filename: PAnsiChar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_load_from_file';
function navdb_apt_load_from_file_w(filename: pcwchar; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_load_from_file_w';
function navdb_apt_load_from_mem(buf: Pointer; len: size_t; on_node_added: navdb_node_added_cb = nil; user_ctx: Pointer = nil): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_load_from_mem';
procedure navdb_apt_unload; cdecl; external LIBNAVDB_DLL name 'navdb_apt_unload';
function navdb_apt_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_is_loaded';
function navdb_apt_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_apt_get_filemap';
function navdb_apt_read_record(node: Pnavdb_node; out_rec: Pnavdb_airport): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_read_record';
function navdb_apt_read_runways(node: Pnavdb_node; out_rwys: Pnavdb_runway; max_rwys: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_read_runways';
function navdb_apt_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_apt_get_index';
function navdb_apt_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_count';
function navdb_apt_at(index: size_t): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_apt_at';
function navdb_apt_array: Pparray; cdecl; external LIBNAVDB_DLL name 'navdb_apt_array';
function navdb_apt_find(id: PAnsiChar; exact_match: cint; visit: navdb_visit_fn; user_ctx: Pointer): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_find';
function navdb_apt_search(id: PAnsiChar; exact_match: cint; out_nodes: Pparray): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_search';
function navdb_apt_find_exact(icao: PAnsiChar): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_apt_find_exact';
function navdb_apt_find_nearest(id: PAnsiChar; lat: cdouble; lon: cdouble; exact_match: cint; out_dist_m: pcdouble): Pnavdb_node; cdecl; external LIBNAVDB_DLL name 'navdb_apt_find_nearest';

function navdb_apt_comms_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_load_from_file';
function navdb_apt_comms_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_load_from_file_w';
function navdb_apt_comms_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_load_from_mem';
procedure navdb_apt_comms_unload; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_unload';
function navdb_apt_comms_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_is_loaded';
function navdb_apt_comms_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_get_filemap';
function navdb_apt_comms_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_get_index';
function navdb_apt_comms_val_block(mm_val: Pointer): Pnavdb_comm_block; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_val_block';
function navdb_apt_comms_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_count';
function navdb_apt_comms_airport_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_airport_count';
function navdb_apt_read_comms(icao: PAnsiChar; out_comms: Pnavdb_apt_comm; max_comms: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_read_comms';
function navdb_apt_read_comms_node(apt_node: Pnavdb_node; out_comms: Pnavdb_apt_comm; max_comms: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_apt_read_comms_node';
procedure navdb_apt_comms_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_apt_comms_shutdown';
procedure navdb_apt_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_apt_shutdown';

{ ============================================================================
  Memory-Mapped Terminal Procedures: SIDs, STARs & Approaches (navdb_proc.h)
  ============================================================================ }
function navdb_proc_val_block(mm_val: Pointer): Pnavdb_proc_block; cdecl; external LIBNAVDB_DLL name 'navdb_proc_val_block';

function navdb_sid_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_load_from_file';
function navdb_sid_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_load_from_file_w';
function navdb_sid_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_load_from_mem';
procedure navdb_sid_unload; cdecl; external LIBNAVDB_DLL name 'navdb_sid_unload';
function navdb_sid_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_is_loaded';
function navdb_sid_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_sid_get_filemap';
function navdb_sid_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_sid_get_index';
function navdb_sid_airport_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_sid_airport_count';
function navdb_sid_exists(icao: PAnsiChar; sid_id: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_exists';
function navdb_sid_list(icao: PAnsiChar; out_infos: Pnavdb_proc_info; max_infos: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_sid_list';
function navdb_sid_list_transitions(icao: PAnsiChar; sid_id: PAnsiChar; out_trans: Pnavdb_proc_trans; max_trans: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_sid_list_transitions';
function navdb_sid_find_for_fix(icao: PAnsiChar; fix_id: PAnsiChar; runway: PAnsiChar; out_sid: PAnsiChar; sid_cap: size_t; out_trans: PAnsiChar; trans_cap: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_sid_find_for_fix';
function navdb_sid_build_route(icao: PAnsiChar; sid_id: PAnsiChar; runway: PAnsiChar; trans_id: PAnsiChar; options: cuint; out_legs: Pnavdb_proc_leg; max_legs: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_sid_build_route';
procedure navdb_sid_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_sid_shutdown';

function navdb_star_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_load_from_file';
function navdb_star_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_load_from_file_w';
function navdb_star_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_load_from_mem';
procedure navdb_star_unload; cdecl; external LIBNAVDB_DLL name 'navdb_star_unload';
function navdb_star_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_is_loaded';
function navdb_star_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_star_get_filemap';
function navdb_star_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_star_get_index';
function navdb_star_airport_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_star_airport_count';
function navdb_star_exists(icao: PAnsiChar; star_id: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_exists';
function navdb_star_list(icao: PAnsiChar; out_infos: Pnavdb_proc_info; max_infos: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_star_list';
function navdb_star_list_transitions(icao: PAnsiChar; star_id: PAnsiChar; out_trans: Pnavdb_proc_trans; max_trans: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_star_list_transitions';
function navdb_star_find_for_fix(icao: PAnsiChar; fix_id: PAnsiChar; runway: PAnsiChar; out_star: PAnsiChar; star_cap: size_t; out_trans: PAnsiChar; trans_cap: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_star_find_for_fix';
function navdb_star_build_route(icao: PAnsiChar; star_id: PAnsiChar; trans_id: PAnsiChar; runway: PAnsiChar; options: cuint; out_legs: Pnavdb_proc_leg; max_legs: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_star_build_route';
procedure navdb_star_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_star_shutdown';

function navdb_app_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_app_load_from_file';
function navdb_app_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_app_load_from_file_w';
function navdb_app_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_app_load_from_mem';
procedure navdb_app_unload; cdecl; external LIBNAVDB_DLL name 'navdb_app_unload';
function navdb_app_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_app_is_loaded';
function navdb_app_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_app_get_filemap';
function navdb_app_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_app_get_index';
function navdb_app_airport_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_app_airport_count';
function navdb_app_list(icao: PAnsiChar; runway_filter: PAnsiChar; out_infos: Pnavdb_app_info; max_infos: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_app_list';
function navdb_app_list_transitions(icao: PAnsiChar; runway: PAnsiChar; app_type: PAnsiChar; out_trans: Pnavdb_proc_trans; max_trans: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_app_list_transitions';
function navdb_app_build_route(icao: PAnsiChar; runway: PAnsiChar; app_type: PAnsiChar; app_trans: PAnsiChar; options: cuint; out_legs: Pnavdb_proc_leg; max_legs: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_app_build_route';
procedure navdb_app_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_app_shutdown';

function navdb_arrival_build_route(icao: PAnsiChar; star_id: PAnsiChar; star_trans: PAnsiChar; runway: PAnsiChar; app_type: PAnsiChar; app_trans: PAnsiChar; options: cuint; out_legs: Pnavdb_proc_leg; max_legs: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_arrival_build_route';
procedure navdb_proc_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_proc_shutdown';

{ ============================================================================
  Memory-Mapped Minimum Sector Altitudes (msa.txt) Handler (navdb_msa.h)
  ============================================================================ }
function navdb_msa_load_from_file(filename: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_load_from_file';
function navdb_msa_load_from_file_w(filename: pcwchar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_load_from_file_w';
function navdb_msa_load_from_mem(buf: Pointer; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_load_from_mem';
procedure navdb_msa_unload; cdecl; external LIBNAVDB_DLL name 'navdb_msa_unload';
function navdb_msa_is_loaded: cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_is_loaded';
function navdb_msa_get_filemap: Pdg_filemap; cdecl; external LIBNAVDB_DLL name 'navdb_msa_get_filemap';
function navdb_msa_get_index: Pmultimap; cdecl; external LIBNAVDB_DLL name 'navdb_msa_get_index';
function navdb_msa_val_block(mm_val: Pointer): Pnavdb_msa_block; cdecl; external LIBNAVDB_DLL name 'navdb_msa_val_block';
function navdb_msa_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_msa_count';
function navdb_msa_center_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_msa_center_count';
function navdb_msa_read(center_id: PAnsiChar; section_filter: AnsiChar; out_msas: Pnavdb_msa; max_msas: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_msa_read';
function navdb_msa_read_node(node: Pnavdb_node; out_msas: Pnavdb_msa; max_msas: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_msa_read_node';
function navdb_msa_sector_altitude(msa: Pnavdb_msa; inbound_bearing_deg: cdouble): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_sector_altitude';
function navdb_msa_altitude_for_bearing(center_id: PAnsiChar; section_filter: AnsiChar; inbound_bearing_deg: cdouble): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_altitude_for_bearing';
function navdb_msa_altitude_at_point(center_node: Pnavdb_node; lat: cdouble; lon: cdouble): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_altitude_at_point';
function navdb_msa_leg_min_altitude(from_node: Pnavdb_node; to_node: Pnavdb_node): cint; cdecl; external LIBNAVDB_DLL name 'navdb_msa_leg_min_altitude';
procedure navdb_msa_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_msa_shutdown';

{ ============================================================================
  Flight Plan, ICAO Route Tokenizer, NAT/PACOT & Auto-Router (navdb_fpl.h)
  ============================================================================ }
function navdb_fpl_create: Pnavdb_fpl; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_create';
procedure navdb_fpl_destroy(fpl: Pnavdb_fpl); cdecl; external LIBNAVDB_DLL name 'navdb_fpl_destroy';
procedure navdb_fpl_clear(fpl: Pnavdb_fpl); cdecl; external LIBNAVDB_DLL name 'navdb_fpl_clear';
function navdb_fpl_leg_count(fpl: Pnavdb_fpl): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_leg_count';
function navdb_fpl_leg_at(fpl: Pnavdb_fpl; index: size_t): Pnavdb_fpl_leg; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_leg_at';
function navdb_fpl_add_alternate(fpl: Pnavdb_fpl; altn_icao: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_add_alternate';
function navdb_fpl_alt_count(fpl: Pnavdb_fpl): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_alt_count';
function navdb_fpl_alt_at(fpl: Pnavdb_fpl; index: size_t): Pnavdb_fpl_alt; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_alt_at';
procedure navdb_fpl_clear_alternates(fpl: Pnavdb_fpl); cdecl; external LIBNAVDB_DLL name 'navdb_fpl_clear_alternates';
function navdb_fpl_recalc(fpl: Pnavdb_fpl): cint; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_recalc';
function navdb_fpl_to_icao_string(fpl: Pnavdb_fpl; out_buf: PAnsiChar; buf_cap: size_t): size_t; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_to_icao_string';
function navdb_fpl_err_string(err_code: cint): PAnsiChar; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_err_string';

function navdb_track_fetch_url(url: PAnsiChar; out_sbuf: Psbuf): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_fetch_url';
function navdb_track_fetch_nat(url: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_fetch_nat';
function navdb_track_fetch_pacot(url: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_fetch_pacot';
function navdb_track_parse_nat(text: PAnsiChar; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_parse_nat';
function navdb_track_parse_pacot(text: PAnsiChar; len: size_t): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_parse_pacot';
function navdb_track_add(id: PAnsiChar; kind: AnsiChar; direction: AnsiChar; min_fl: cint; max_fl: cint; route_str: PAnsiChar): cint; cdecl; external LIBNAVDB_DLL name 'navdb_track_add';
function navdb_track_find(id: PAnsiChar): Pnavdb_oceanic_track; cdecl; external LIBNAVDB_DLL name 'navdb_track_find';
function navdb_track_count: size_t; cdecl; external LIBNAVDB_DLL name 'navdb_track_count';
function navdb_track_at(index: size_t): Pnavdb_oceanic_track; cdecl; external LIBNAVDB_DLL name 'navdb_track_at';
procedure navdb_track_clear; cdecl; external LIBNAVDB_DLL name 'navdb_track_clear';

function navdb_fpl_parse_icao(fpl: Pnavdb_fpl; route_str: PAnsiChar; opts: Pnavdb_fpl_parse_opts; out_diag: Pnavdb_fpl_diag): cint; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_parse_icao';
function navdb_fpl_validate_icao(route_str: PAnsiChar; opts: Pnavdb_fpl_parse_opts; out_diag: Pnavdb_fpl_diag): cint; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_validate_icao';
function navdb_fpl_autoroute(fpl: Pnavdb_fpl; opts: Pnavdb_autoroute_opts; out_diag: Pnavdb_fpl_diag): cint; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_autoroute';
procedure navdb_fpl_set_leg_cb(cb: navdb_fpl_leg_cb; user_ctx: Pointer); cdecl; external LIBNAVDB_DLL name 'navdb_fpl_set_leg_cb';
function navdb_fpl_get_leg_cb(out_user_ctx: PPointer): navdb_fpl_leg_cb; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_get_leg_cb';
procedure navdb_fpl_shutdown; cdecl; external LIBNAVDB_DLL name 'navdb_fpl_shutdown';

{ ============================================================================
  Delphi / Free Pascal Convenience Helpers
  ============================================================================ }
function navdb_cycle_str: string; inline;
function navdb_version_str: string; inline;
function navdb_validity_str: string; inline;

implementation

function navdb_cycle_str: string;
begin
  Result := string(AnsiString(sbuf_cstr(navdb_get_cycle)));
end;

function navdb_version_str: string;
begin
  Result := string(AnsiString(sbuf_cstr(navdb_get_version)));
end;

function navdb_validity_str: string;
begin
  Result := string(AnsiString(sbuf_cstr(navdb_get_validity)));
end;

end.
