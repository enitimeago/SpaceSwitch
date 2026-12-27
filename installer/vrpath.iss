// Pascal Script functions of LHSync.iss that read SteamVR's openvrpaths.vrpath.
// Included in the [Code] section of LHSync.iss and of tests/tools/vrpath_test.iss.
//
// openvrpaths.vrpath is a UTF-8 JSON object. "runtime" is an array of SteamVR folders; vrpathreg.exe is
// bin\win64\vrpathreg.exe in one of them. "external_drivers" is an array of registered driver folders.

// Appends the strings of the JSON array that follows the key "Key" in Json to Items.
// Result: False when the key is absent or the array is malformed; Items then holds the strings read before the fault.
function JsonStringArray(const Json, Key: String; Items: TStringList): Boolean;
var
  I, N: Integer;
  C: Char;
  S, Hex: String;
begin
  Result := False;
  I := Pos('"' + Key + '"', Json);
  if I = 0 then
    Exit;
  N := Length(Json);
  I := I + Length(Key) + 2;
  while (I <= N) and ((Json[I] = ' ') or (Json[I] = #9) or (Json[I] = #10) or (Json[I] = #13)) do
    I := I + 1;
  if (I > N) or (Json[I] <> ':') then
    Exit;
  I := I + 1;
  while (I <= N) and ((Json[I] = ' ') or (Json[I] = #9) or (Json[I] = #10) or (Json[I] = #13)) do
    I := I + 1;
  if (I > N) or (Json[I] <> '[') then
    Exit;
  I := I + 1;
  while I <= N do
  begin
    C := Json[I];
    if (C = ' ') or (C = #9) or (C = #10) or (C = #13) or (C = ',') then
      I := I + 1
    else if C = ']' then
    begin
      Result := True;
      Exit;
    end
    else if C = '"' then
    begin
      S := '';
      I := I + 1;
      while (I <= N) and (Json[I] <> '"') do
      begin
        if Json[I] = '\' then
        begin
          if I + 1 > N then
            Exit;
          I := I + 1;
          case Json[I] of
            '"': S := S + '"';
            '\': S := S + '\';
            '/': S := S + '/';
            'b': S := S + #8;
            'f': S := S + #12;
            'n': S := S + #10;
            'r': S := S + #13;
            't': S := S + #9;
            'u':
              begin
                if I + 4 > N then
                  Exit;
                Hex := Copy(Json, I + 1, 4);
                S := S + Chr(StrToIntDef('$' + Hex, 63));
                I := I + 4;
              end;
          else
            Exit;
          end;
        end
        else
          S := S + Json[I];
        I := I + 1;
      end;
      if I > N then
        Exit;
      Items.Add(S);
      I := I + 1;
    end
    else
      Exit;
  end;
end;

// Text of openvrpaths.vrpath, decoded from UTF-8. Empty when the file does not exist or cannot be read.
function ReadVrPathFile(const FileName: String): String;
var
  Raw: AnsiString;
begin
  Result := '';
  if LoadStringFromFile(FileName, Raw) then
    Result := UTF8Decode(Raw);
end;

// Full path of vrpathreg.exe from the text of openvrpaths.vrpath: bin\win64\vrpathreg.exe in the first "runtime"
// folder that holds it. Empty when no folder holds it.
function VrPathRegFromJson(const Json: String): String;
var
  Folders: TStringList;
  I: Integer;
  Exe: String;
begin
  Result := '';
  Folders := TStringList.Create;
  try
    JsonStringArray(Json, 'runtime', Folders);
    for I := 0 to Folders.Count - 1 do
    begin
      Exe := AddBackslash(Folders[I]) + 'bin\win64\vrpathreg.exe';
      if FileExists(Exe) then
      begin
        Result := Exe;
        Exit;
      end;
    end;
  finally
    Folders.Free;
  end;
end;

// Appends to Items every "external_drivers" folder of the text of openvrpaths.vrpath that holds DllRelPath
// (for example bin\win64\driver_questlhsync.dll), without a trailing backslash.
procedure DriverFoldersWithFile(const Json, DllRelPath: String; Items: TStringList);
var
  Folders: TStringList;
  I: Integer;
begin
  Folders := TStringList.Create;
  try
    JsonStringArray(Json, 'external_drivers', Folders);
    for I := 0 to Folders.Count - 1 do
      if FileExists(AddBackslash(Folders[I]) + DllRelPath) then
        Items.Add(RemoveBackslashUnlessRoot(Folders[I]));
  finally
    Folders.Free;
  end;
end;
