$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$natives = Join-Path $root "ext\natives"

$cppTypes = @{ "int" = "int"; "BOOL" = "bool"; "float" = "float"; "Entity" = "Entity"; "Vector3" = "Vector3"; "const char*" = "const char *"; "Any*" = "Any *"; "Any&" = "Any *"; "int*" = "int *"; "float*" = "float *"; "BOOL*" = "bool *"; "Vector3*" = "Vector3 *"; "Entity*" = "Entity *" }
$cppResults = @{ "void" = "void"; "int" = "int"; "BOOL" = "bool"; "float" = "float"; "Entity" = "Entity"; "Vector3" = "Vector3" }
$cppTakes = @{ "void" = "none"; "int" = "integer"; "BOOL" = "boolean"; "float" = "number"; "Entity" = "entity"; "Vector3" = "vector" }
$bloodTypes = @{ "int" = "i32"; "BOOL" = "bool"; "float" = "f32"; "Entity" = "engine.Entity"; "Vector3" = "engine.Vector3"; "const char*" = "str"; "Any*" = "u64"; "Any&" = "u64"; "int*" = "i32"; "float*" = "f32"; "BOOL*" = "bool"; "Vector3*" = "engine.Vector3"; "Entity*" = "engine.Entity" }
$bloodResults = @{ "void" = $null; "int" = "i32"; "BOOL" = "bool"; "float" = "f32"; "Entity" = "engine.Entity"; "Vector3" = "engine.Vector3" }
$bloodPuts = @{ "int" = "int"; "BOOL" = "bool"; "float" = "float"; "Entity" = "entity"; "Vector3" = "vector" }
$bloodTakes = @{ "int" = "integer"; "BOOL" = "boolean"; "float" = "number"; "Entity" = "entity"; "Vector3" = "vector" }
$csTypes = @{ "int" = "int"; "BOOL" = "bool"; "float" = "float"; "Entity" = "Entity"; "Vector3" = "Vector3"; "const char*" = "string"; "Any*" = "ref Any"; "Any&" = "ref Any"; "int*" = "ref int"; "float*" = "ref float"; "BOOL*" = "ref bool"; "Vector3*" = "ref Vector3"; "Entity*" = "ref Entity" }
$csResults = @{ "void" = "void"; "int" = "int"; "BOOL" = "bool"; "float" = "float"; "Entity" = "Entity"; "Vector3" = "Vector3" }
$csRuns = @{ "void" = "Run"; "int" = "RunInt"; "BOOL" = "RunBool"; "float" = "RunFloat"; "Entity" = "RunEntity"; "Vector3" = "RunVector" }
$csTakes = @{ "any" = "TookAny"; "int" = "TookInt"; "float" = "TookFloat"; "bool" = "TookBool"; "vector" = "TookVector"; "entity" = "TookEntity" }
$csKeywords = @("abstract", "as", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class", "const", "continue", "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit", "extern", "false", "finally", "fixed", "float", "for", "foreach", "goto", "if", "implicit", "in", "int", "interface", "internal", "is", "lock", "long", "namespace", "new", "null", "object", "operator", "out", "override", "params", "private", "protected", "public", "readonly", "ref", "return", "sbyte", "sealed", "short", "sizeof", "stackalloc", "static", "string", "struct", "switch", "this", "throw", "true", "try", "typeof", "uint", "ulong", "unchecked", "unsafe", "ushort", "using", "virtual", "void", "volatile", "while", "call", "result")
$outs = @{ "Any*" = "any"; "Any&" = "any"; "int*" = "int"; "float*" = "float"; "BOOL*" = "bool"; "Vector3*" = "vector"; "Entity*" = "entity" }
$cppKeywords = @("alignas", "alignof", "and", "asm", "auto", "bool", "break", "case", "catch", "char", "class", "const", "continue", "default", "delete", "do", "double", "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new", "not", "operator", "or", "private", "protected", "public", "register", "return", "short", "signed", "sizeof", "static", "struct", "switch", "template", "this", "throw", "true", "try", "typedef", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "while", "call", "args")
$bloodKeywords = @("as", "assert", "break", "catch", "const", "continue", "defer", "else", "enum", "errdefer", "extern", "fail", "fails", "false", "fn", "for", "if", "impl", "in", "is", "let", "linear", "loop", "match", "move", "mut", "namespace", "needs", "priv", "provide", "pub", "return", "self", "service", "struct", "test", "trait", "true", "try", "type", "use", "where", "while", "call", "engine")

function Unique($names, $keywords) {
        $seen = @{}
        $out = @()
        foreach ($name in $names) {
                if ($keywords -ccontains $name) {
                        $name = $name + "_"
                }
                $count = if ($seen.ContainsKey($name)) { $seen[$name] } else { 0 }
                $seen[$name] = $count + 1
                $out += if ($count -eq 0) { $name } else { "{0}_{1}" -f $name, $count }
        }
        return ,$out
}

$database = [System.IO.File]::ReadAllText((Join-Path $natives "natives.json")) | ConvertFrom-Json
$known = @{}
foreach ($space in $database.PSObject.Properties) {
        foreach ($entry in $space.Value.PSObject.Properties) {
                $known[[Convert]::ToUInt64($entry.Name.Substring(2), 16)] = @($space.Name, $entry.Value)
        }
}
$rows = New-Object System.Collections.Generic.List[object]
foreach ($line in [System.IO.File]::ReadAllText((Join-Path $natives "hashes-1.0.2.1.txt")).Split("`n")) {
        if (-not $line) {
                continue
        }
        $hash = [Convert]::ToUInt64($line.Split(" ")[0].Substring(2), 16)
        $space, $entry = $known[$hash]
        if ($null -eq $entry.return -or $null -eq $entry.params) {
                continue
        }
        $params = @($entry.params | ForEach-Object { ,@($_.type, $_.name) })
        $rows.Add([pscustomobject]@{ Space = $space; Name = $entry.name; Hash = $hash; Result = $entry.return; Params = $params; Index = $rows.Count })
}
$rows.Sort([System.Comparison[object]] {
        param($a, $b)
        $order = [string]::CompareOrdinal($a.Space, $b.Space)
        if ($order -eq 0) {
                $order = [string]::CompareOrdinal($a.Name, $b.Name)
        }
        if ($order -eq 0) {
                $order = $a.Index.CompareTo($b.Index)
        }
        return $order
})

foreach ($row in $rows) {
        $slots = 0
        foreach ($param in $row.Params) {
                $slots += if ($param[0] -eq "Entity" -or $param[0] -eq "Vector3") { 2 } else { 1 }
        }
        if ($slots -gt 32) {
                Write-Host ("{0} takes {1} argument slots, more than the 32 a native call carries" -f $row.Name, $slots)
                exit 1
        }
}

$cpp = New-Object System.Collections.Generic.List[string]
$cpp.AddRange([string[]]@("#pragma once", "", "#include `"../../scripthook.h`"", ""))
$space = $null
foreach ($row in $rows) {
        if ($row.Space -cne $space) {
                if ($null -ne $space) {
                        $cpp.RemoveAt($cpp.Count - 1)
                        $cpp.AddRange([string[]]@("}", ""))
                }
                $space = $row.Space
                $cpp.Add("namespace $space {")
        }
        $names = Unique @($row.Params | ForEach-Object { $_[1] }) $cppKeywords
        $signature = @()
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $type = $cppTypes[$row.Params[$i][0]]
                $signature += $type + $(if ($type.EndsWith("*")) { "" } else { " " }) + $names[$i]
        }
        $cpp.Add(("        inline {0} {1}({2})" -f $cppResults[$row.Result], $row.Name, ($signature -join ", ")))
        $cpp.Add("        {")
        $cpp.Add("                engine::detail::Call call;")
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $cpp.Add(("                call.{0}({1});" -f $(if ($outs.ContainsKey($row.Params[$i][0])) { "out" } else { "put" }), $names[$i]))
        }
        $cpp.Add(("                {0}call.{1}(0x{2:X16}ull);" -f $(if ($row.Result -eq "void") { "" } else { "return " }), $cppTakes[$row.Result], $row.Hash))
        $cpp.Add("        }")
        $cpp.Add("")
}
if ($null -ne $space) {
        if ($cpp[$cpp.Count - 1] -eq "") {
                $cpp.RemoveAt($cpp.Count - 1)
        }
        $cpp.AddRange([string[]]@("}", ""))
}

$blood = New-Object System.Collections.Generic.List[string]
$space = $null
foreach ($row in $rows) {
        if ($row.Space -cne $space) {
                $space = $row.Space
                $blood.Add("namespace " + $space.ToLowerInvariant().TrimStart("_"))
                $blood.Add("")
        }
        $lowered = $row.Name.ToLowerInvariant()
        if ($lowered.StartsWith("_0x")) {
                $lowered = "native_" + $lowered.Substring(3)
        }
        $names = Unique @($row.Params | ForEach-Object { $_[1].ToLowerInvariant() }) $bloodKeywords
        $signature = @()
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $kind = $row.Params[$i][0]
                $signature += "{0}{1}: {2}" -f $(if ($outs.ContainsKey($kind)) { "mut " } else { "" }), $names[$i], $bloodTypes[$kind]
        }
        $returns = $bloodResults[$row.Result]
        $blood.Add(("pub fn {0}({1}){2} needs {{ engine.Host }} {{" -f $lowered, ($signature -join ", "), $(if ($returns) { " -> " + $returns } else { "" })))
        $blood.Add("        let call = engine.Call.new()")
        $taken = @()
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $kind = $row.Params[$i][0]
                if ($outs.ContainsKey($kind)) {
                        $blood.Add(("        call.out_{0}({1})" -f $outs[$kind], $names[$i]))
                        $taken += ,@($outs[$kind], $names[$i])
                } elseif ($kind -eq "const char*") {
                        $blood.Add(("        call.put_text({0})" -f $names[$i]))
                } else {
                        $blood.Add(("        call.put_{0}({1})" -f $bloodPuts[$kind], $names[$i]))
                }
        }
        $blood.Add(("        call.run(0x{0:X16})" -f $row.Hash))
        for ($slot = 0; $slot -lt $taken.Count; $slot++) {
                $blood.Add(("        {0} = call.took_{1}({2})" -f $taken[$slot][1], $taken[$slot][0], $slot))
        }
        if ($returns) {
                $blood.Add(("        call.{0}()" -f $bloodTakes[$row.Result]))
        }
        $blood.AddRange([string[]]@("}", ""))
}

$cs = New-Object System.Collections.Generic.List[string]
$space = $null
foreach ($row in $rows) {
        if ($row.Space -cne $space) {
                if ($null -ne $space) {
                        $cs.RemoveAt($cs.Count - 1)
                        $cs.AddRange([string[]]@("}", ""))
                }
                $space = $row.Space
                $cs.Add("public static class $space {")
        }
        $names = Unique @($row.Params | ForEach-Object { $_[1] }) $csKeywords
        $signature = @()
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $signature += $csTypes[$row.Params[$i][0]] + " " + $names[$i]
        }
        $cs.Add(("        public static {0} {1}({2})" -f $csResults[$row.Result], $row.Name, ($signature -join ", ")))
        $cs.Add("        {")
        $cs.Add("                NativeCall call = default;")
        $taken = @()
        for ($i = 0; $i -lt $row.Params.Count; $i++) {
                $kind = $row.Params[$i][0]
                if ($outs.ContainsKey($kind)) {
                        $cs.Add(("                call.Out({0});" -f $names[$i]))
                        $taken += ,@($outs[$kind], $names[$i])
                } else {
                        $cs.Add(("                call.Put({0});" -f $names[$i]))
                }
        }
        $run = "call.{0}(0x{1:X16}ul)" -f $csRuns[$row.Result], $row.Hash
        if ($row.Result -eq "void") {
                $cs.Add("                $run;")
        } elseif ($taken.Count -eq 0) {
                $cs.Add("                return $run;")
        } else {
                $cs.Add(("                {0} result = {1};" -f $csResults[$row.Result], $run))
        }
        for ($slot = 0; $slot -lt $taken.Count; $slot++) {
                $cs.Add(("                {0} = call.{1}({2});" -f $taken[$slot][1], $csTakes[$taken[$slot][0]], $slot))
        }
        if ($row.Result -ne "void" -and $taken.Count -gt 0) {
                $cs.Add("                return result;")
        }
        $cs.Add("        }")
        $cs.Add("")
}
if ($null -ne $space) {
        if ($cs[$cs.Count - 1] -eq "") {
                $cs.RemoveAt($cs.Count - 1)
        }
        $cs.AddRange([string[]]@("}", ""))
}

$encoding = New-Object System.Text.UTF8Encoding $false
[System.IO.File]::WriteAllText((Join-Path $natives "natives.h"), ($cpp -join "`n"), $encoding)
[System.IO.File]::WriteAllText((Join-Path $natives "natives.blood"), (($blood -join "`n").TrimEnd("`n") + "`n"), $encoding)
[System.IO.File]::WriteAllText((Join-Path $natives "natives.cs"), ($cs -join "`n"), $encoding)
Write-Host ("{0} natives written to ext\natives\natives.h, natives.blood and natives.cs" -f $rows.Count)
exit 0
