function Get-ChessMusicFiles {
    # Read the same comma-separated ID lists that initialize the C++ playlists.
    foreach ($pool in 'Chess', 'Battle') {
        $list = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot "../src/${pool}Music.inc")
        foreach ($id in $list.Split(',')) {
            "music/$([int]::Parse($id.Trim())).mid"
        }
    }
}
