param(
    [string]$BaseUrl = "https://localhost/api",
    [int]$Count = 9,
    [string]$PwdMd5 = "e10adc3949ba59abbe56e057f20f883e",
    [string]$MysqlContainer = "tc_fcgi_mysql",
    [string]$MysqlUser = "cloudarchive",
    [string]$MysqlPassword = "123456",
    [string]$MysqlDb = "cloudarchive"
)

$ErrorActionPreference = "Stop"
$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)

function Post-Json([string]$Url, [hashtable]$Body) {
    $tmp = [System.IO.Path]::GetTempFileName()
    try {
        [System.IO.File]::WriteAllText($tmp, ($Body | ConvertTo-Json -Compress), $Utf8NoBom)
        $resp = curl.exe -k -sS $Url -X POST -H "Content-Type: application/json" --data-binary "@$tmp"
        return ($resp | ConvertFrom-Json)
    }
    finally {
        Remove-Item -LiteralPath $tmp -ErrorAction SilentlyContinue
    }
}

function Require-Ok([object]$Resp, [string]$Step) {
    if ($null -eq $Resp -or $Resp.code -ne 0) {
        throw "$Step failed: $($Resp | ConvertTo-Json -Compress)"
    }
}

if ($Count -le 0) {
    throw "Count must be > 0"
}

$ts = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
$user = "lbsmoke_$ts"
$nick = "lbnick_$ts"

$reg = Post-Json "$BaseUrl/auth?cmd=register" @{
    userName = $user
    nickName = $nick
    firstPwd = $PwdMd5
    phone = "13800138000"
    email = "$user@test.local"
}
Require-Ok $reg "register"

$login = Post-Json "$BaseUrl/auth?cmd=login" @{
    user = $user
    pwd  = $PwdMd5
}
Require-Ok $login "login"
$token = [string]$login.token
if ([string]::IsNullOrEmpty($token)) {
    throw "login failed: empty token"
}

$rows = @()
for ($i = 1; $i -le $Count; $i++) {
    $filename = "lb_smoke_$i.txt"
    $filepath = Join-Path $env:TEMP $filename
    $content = "lb-smoke-$i-$(Get-Date -Format o)-$([guid]::NewGuid().ToString('N'))"
    [System.IO.File]::WriteAllText($filepath, $content, $Utf8NoBom)

    $md5 = (Get-FileHash -Algorithm MD5 $filepath).Hash.ToLower()
    $size = (Get-Item $filepath).Length

    $init = Post-Json "$BaseUrl/file?cmd=chunk_init" @{
        user = $user
        token = $token
        filename = $filename
        md5 = $md5
        size = $size
        chunkCount = 1
    }
    Require-Ok $init "chunk_init($i)"

    $uploadRaw = curl.exe -k -sS "$BaseUrl/file?cmd=chunk_upload&md5=$md5&index=0&user=$user&token=$token" -X POST --data-binary "@$filepath"
    $upload = $uploadRaw | ConvertFrom-Json
    Require-Ok $upload "chunk_upload($i)"

    $merge = Post-Json "$BaseUrl/file?cmd=chunk_merge" @{
        user = $user
        token = $token
        md5 = $md5
        filename = $filename
    }
    Require-Ok $merge "chunk_merge($i)"

    $sql = "select file_id, url from file_info where md5='$md5' limit 1;"
    $dbRow = & docker exec $MysqlContainer mysql "-u$MysqlUser" "-p$MysqlPassword" "-D$MysqlDb" "-N" "-e" $sql
    $dbRow = ($dbRow | Out-String).Trim()
    if ([string]::IsNullOrEmpty($dbRow)) {
        throw "mysql query failed: empty row for md5=$md5"
    }
    $parts = $dbRow -split "`t", 2
    if ($parts.Count -lt 2) {
        throw "mysql query failed: invalid row format for md5=$md5, row=$dbRow"
    }
    $fileId = $parts[0].Trim()
    $url = $parts[1].Trim()
    if ([string]::IsNullOrEmpty($fileId)) {
        throw "mysql query failed: empty file_id for md5=$md5"
    }
    if ([string]::IsNullOrEmpty($url)) {
        throw "mysql query failed: empty url for md5=$md5"
    }
    if ($url -notmatch '^/group[0-9]+/') {
        throw "url format invalid (expect relative /group path): md5=$md5 url=$url"
    }

    $group = $fileId.Split('/')[0]
    $rows += [PSCustomObject]@{
        idx = $i
        group = $group
        file_id = $fileId
        url = $url
        md5 = $md5
    }
}

$dist = $rows | Group-Object group | Sort-Object Name | ForEach-Object {
    [PSCustomObject]@{ group = $_.Name; count = $_.Count }
}

"USER=$user"
"TOKEN=$token"
"DETAILS_BEGIN"
$rows | ForEach-Object { "idx=$($_.idx) group=$($_.group) file_id=$($_.file_id) url=$($_.url) md5=$($_.md5)" }
"DETAILS_END"
"DIST_BEGIN"
$dist | ForEach-Object { "group=$($_.group) count=$($_.count)" }
"DIST_END"
