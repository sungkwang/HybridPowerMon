# List processes that have GPU engine counters, per adapter LUID (performance counters do not wake the dGPU).
$s = (Get-Counter '\GPU Engine(*)\Running Time' -ErrorAction SilentlyContinue).CounterSamples
$s | ForEach-Object { if ($_.InstanceName -match 'pid_(\d+)_luid_(0x\w+_0x\w+)') { [pscustomobject]@{ pid = [int]$matches[1]; luid = $matches[2] } } } |
    Sort-Object luid, pid -Unique | ForEach-Object { $p = Get-Process -Id $_.pid -ErrorAction SilentlyContinue; '{0} {1} {2}' -f $_.luid, $_.pid, $p.ProcessName }
