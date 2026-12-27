; Test of installer/vrpath.iss. Compiled and run by tests/tools/test_installer_script.py.
; Defines: OutFile (result file), OutputDir. The setup runs the cases in InitializeSetup, writes one line per case
; ("PASS <name>" or "FAIL <name>: ...") to OutFile and ends without installing.

#ifndef OutFile
  #error OutFile is not defined
#endif
#ifndef OutputDir
  #define OutputDir SourcePath
#endif

[Setup]
AppName=vrpath test
AppVersion=0
DefaultDirName={tmp}\vrpath-test
PrivilegesRequired=lowest
Uninstallable=no
CreateAppDir=no
OutputDir={#OutputDir}
OutputBaseFilename=vrpath_test

[Code]
#include "..\..\installer\vrpath.iss"

var
  Results: TStringList;

procedure Expect(const Name, Got, Want: String);
begin
  if Got = Want then
    Results.Add('PASS ' + Name)
  else
    Results.Add('FAIL ' + Name + ': got [' + Got + '] want [' + Want + ']');
end;

function JsonEscape(const S: String): String;
begin
  Result := S;
  StringChangeEx(Result, '\', '\\', True);
end;

function Joined(Items: TStringList): String;
var
  I: Integer;
begin
  Result := '';
  for I := 0 to Items.Count - 1 do
  begin
    if I > 0 then
      Result := Result + '|';
    Result := Result + Items[I];
  end;
end;

procedure MakeFile(const Path: String);
begin
  ForceDirectories(ExtractFileDir(Path));
  SaveStringToFile(Path, 'x', False);
end;

function InitializeSetup: Boolean;
var
  Items: TStringList;
  Ok: Boolean;
  Tmp, Json, Rt1, Rt2, Old1, Old2, New1: String;
begin
  Results := TStringList.Create;
  Items := TStringList.Create;
  Tmp := ExpandConstant('{tmp}');

  Ok := JsonStringArray('{"runtime" : [ "C:\\a\/b","x\"y", "\u00e9\t" ], "x": 1}', 'runtime', Items);
  Expect('array.ok', IntToStr(Ord(Ok)), '1');
  Expect('array.items', Joined(Items), 'C:\a/b|x"y|' + Chr($e9) + #9);

  Items.Clear;
  Ok := JsonStringArray('{"runtime":[]}', 'runtime', Items);
  Expect('array.empty', IntToStr(Ord(Ok)) + ':' + IntToStr(Items.Count), '1:0');

  Items.Clear;
  Ok := JsonStringArray('{"config":["a"]}', 'runtime', Items);
  Expect('array.absent', IntToStr(Ord(Ok)) + ':' + IntToStr(Items.Count), '0:0');

  Items.Clear;
  Ok := JsonStringArray('{"runtime":["a", "b"', 'runtime', Items);
  Expect('array.unterminated', IntToStr(Ord(Ok)) + ':' + Joined(Items), '0:a|b');

  Items.Clear;
  Ok := JsonStringArray('{"runtime":"a"}', 'runtime', Items);
  Expect('array.not_array', IntToStr(Ord(Ok)), '0');

  Rt1 := Tmp + '\rt1';
  Rt2 := Tmp + '\rt2';
  ForceDirectories(Rt1);
  MakeFile(Rt2 + '\bin\win64\vrpathreg.exe');
  Json := '{' + #13#10 + #9 + '"runtime" : [' + #13#10 + #9#9 + '"' + JsonEscape(Rt1) + '",' + #13#10 + #9#9 + '"' +
          JsonEscape(Rt2) + '"' + #13#10 + #9 + '],' + #13#10 + #9 + '"version" : 1' + #13#10 + '}';
  Expect('vrpathreg.second_runtime', VrPathRegFromJson(Json), Rt2 + '\bin\win64\vrpathreg.exe');
  Expect('vrpathreg.none', VrPathRegFromJson('{"runtime":["' + JsonEscape(Rt1) + '"]}'), '');
  Expect('vrpathreg.no_key', VrPathRegFromJson('{}'), '');

  Old1 := Tmp + '\drivers\old1';
  Old2 := Tmp + '\drivers\old2';
  New1 := Tmp + '\drivers\new1';
  MakeFile(Old1 + '\bin\win64\driver_questlhsync.dll');
  MakeFile(Old2 + '\bin\win64\driver_questlhsync.dll');
  MakeFile(New1 + '\bin\win64\driver_lhsync.dll');
  Json := '{"external_drivers":["' + JsonEscape(Old1) + '","' + JsonEscape(New1) + '","' + JsonEscape(Old2) +
          '\\"],"runtime":["' + JsonEscape(Rt2) + '"]}';
  Items.Clear;
  DriverFoldersWithFile(Json, 'bin\win64\driver_questlhsync.dll', Items);
  Expect('drivers.old', Joined(Items), Old1 + '|' + Old2);
  Items.Clear;
  DriverFoldersWithFile('{"runtime":[]}', 'bin\win64\driver_questlhsync.dll', Items);
  Expect('drivers.no_key', IntToStr(Items.Count), '0');

  SaveStringToFile(Tmp + '\utf8.vrpath', UTF8Encode('{"runtime":["C:\\' + Chr($e9) + Chr($4e2d) + '"]}'), False);
  Items.Clear;
  JsonStringArray(ReadVrPathFile(Tmp + '\utf8.vrpath'), 'runtime', Items);
  Expect('file.utf8', Joined(Items), 'C:\' + Chr($e9) + Chr($4e2d));
  Expect('file.missing', ReadVrPathFile(Tmp + '\absent.vrpath'), '');

  Results.SaveToFile('{#OutFile}');
  Items.Free;
  Results.Free;
  Result := False;
end;
