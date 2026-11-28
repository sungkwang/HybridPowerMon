# HP OMEN only. Re-sends the GPU power setting the HP firmware already holds (reads HP WMI 0x21, writes the same
# bytes to 0x22). With NVIDIA driver 577 on an OMEN MAX 16 (BIOS F.07) the GPU stayed capped near 60 W after a
# runtime D3 wake until this was sent again. Driver 621.40 (NVPCF 620.67) no longer needs it.
# Started by HybridPowerMon when resend_on_wake=1. Needs administrator rights (TrafficMonitor running elevated).
# The WMI call shape follows the Ohman project (tools\check-gpupower.ps1).
$log = Join-Path $PSScriptRoot 'HybridPowerMon-omen-resend.log'
$intf = Get-WmiObject -Namespace root\wmi -Class hpqBIntM -ErrorAction SilentlyContinue | Select-Object -First 1
function Call($type, [byte[]]$data, $outSize) {
    $in = ([wmiclass]"root\wmi:hpqBDataIn").CreateInstance()
    $in.Sign = [byte[]](0x53,0x45,0x43,0x55); $in.Command = 0x20008; $in.CommandType = $type; $in.Size = $data.Length; $in.hpqBData = $data
    try { $mp = $intf.GetMethodParameters("hpqBIOSInt$outSize"); $mp.InData = $in; $r = $intf.InvokeMethod("hpqBIOSInt$outSize", $mp, $null) } catch { return $null }
    $od = $r.OutData
    [pscustomobject]@{ rc = $od.rwReturnCode; data = @($od.Data) }
}
$msg = if (-not $intf) { 'no hpqBIntM (not an HP laptop, or not elevated)' } else {
    $r = Call 0x21 ([byte[]](0,0,0,0)) 4
    if (-not $r -or $r.rc -ne 0 -or $r.data.Count -lt 4) { 'read 0x21 failed' } else {
        [byte[]]$same = $r.data[0..3]
        $s = Call 0x22 $same 0
        "0x22 {$($same -join ',')} rc=$(if ($s) { $s.rc } else { 'call failed' })"
    }
}
if ((Test-Path $log) -and (Get-Item $log).Length -gt 200KB) { Remove-Item $log }
'{0:yyyy-MM-dd HH:mm:ss} {1} {2}' -f (Get-Date), $args[0], $msg | Add-Content $log
