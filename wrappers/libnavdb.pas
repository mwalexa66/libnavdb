{===============================================================================
  libnavdb.pas - Delphi & Free Pascal Import Wrapper for libnavdb

  - Compatible with Embarcadero Delphi (Win32 / Win64) and Free Pascal (FPC).
  - Depends on libdglib.pas (for Psbuf, pcwchar, size_t, cint, and sbuf_cstr).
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

  { Cycle module constants (navdb_cycle.h) }
  NAVDB_CYCLE_UNKNOWN = 'Unknown';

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
