# Python takes the same byte lock while copying its private CLI runtime.
function Enter-NativeBuildLock {
    $dir = [IO.Directory]::CreateDirectory((Join-Path $PSScriptRoot '..\build'))
    $gate = [IO.File]::Open((Join-Path $dir.FullName 'native.lock'), 'OpenOrCreate', 'ReadWrite', 'ReadWrite')
    try {
        $deadline = [DateTime]::UtcNow.AddSeconds(10)
        while ($true) {
            try { $gate.Lock(0, 1); return $gate }
            catch [IO.IOException] {
                if ([DateTime]::UtcNow -ge $deadline) {
                    throw "Timed out after 10 seconds waiting for the native build lock at $($gate.Name). Retry when the other build or CLI copy finishes."
                }
                Start-Sleep -Milliseconds 100
            }
        }
    } catch {
        $gate.Dispose()
        throw
    }
}
