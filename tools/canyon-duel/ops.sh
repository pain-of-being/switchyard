#!/usr/bin/env bash
# Operator view of the Canyon duel host: status | wake | stop | hold <minutes>|off | maintenance on|off.
# Set AWS to a wrapper for a non-default profile and SWITCHYARD_BUCKET to the project bucket.
set -euo pipefail
aws_cli="${AWS:-aws}"
bucket="${SWITCHYARD_BUCKET:?Set SWITCHYARD_BUCKET to the project bucket name}"
host="$("$aws_cli" cloudformation describe-stacks --stack-name switchyard-canyon-duel \
  --query "Stacks[0].Outputs[?OutputKey=='InstanceId'].OutputValue" --output text)"

case "${1:-status}" in
  status)
    "$aws_cli" ec2 describe-instances --instance-ids "$host" \
      --query 'Reservations[0].Instances[0].[InstanceId,InstanceType,State.Name,PublicIpAddress,LaunchTime]' --output text
    "$aws_cli" s3 cp "s3://$bucket/deployments/canyon-duel/state/host.json" - 2>/dev/null || echo "no host heartbeat yet"
    echo ;;
  wake) "$aws_cli" ec2 start-instances --instance-ids "$host" --query 'StartingInstances[0].CurrentState.Name' --output text ;;
  stop) "$aws_cli" ec2 stop-instances --instance-ids "$host" --query 'StoppingInstances[0].CurrentState.Name' --output text ;;
  hold)
    # Idle minutes before the host stops itself (5-180, default 20). The 4-hour uptime cap still applies.
    if [ "${2:-off}" = off ]; then "$aws_cli" ec2 delete-tags --resources "$host" --tags Key=DuelIdleMinutes
    else "$aws_cli" ec2 create-tags --resources "$host" --tags Key=DuelIdleMinutes,Value="$2"; fi ;;
  maintenance)
    if [ "${2:-}" = on ]; then "$aws_cli" ec2 create-tags --resources "$host" --tags Key=DuelMaintenance,Value=1
    else "$aws_cli" ec2 delete-tags --resources "$host" --tags Key=DuelMaintenance; fi ;;
  *) echo "usage: $0 status|wake|stop|hold <minutes>|off|maintenance on|off" >&2; exit 2 ;;
esac
