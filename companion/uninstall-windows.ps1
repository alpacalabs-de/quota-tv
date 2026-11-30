# Removes the QuotaTV scheduled task.
Stop-ScheduledTask -TaskName "QuotaTV" -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName "QuotaTV" -Confirm:$false -ErrorAction SilentlyContinue
Write-Host "Removed."
