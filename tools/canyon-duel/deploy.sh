#!/usr/bin/env bash
# Deploy or update the Canyon duel stack beside switchyard-pilot-accounts. Run from WSL or Bash with AWS CLI v2;
# set AWS to a wrapper for a non-default profile and SWITCHYARD_BUCKET to the existing private project bucket.
set -euo pipefail
aws_cli="${AWS:-aws}"
bucket="${SWITCHYARD_BUCKET:?Set SWITCHYARD_BUCKET to the project bucket name}"
stack=switchyard-canyon-duel
pilot=switchyard-pilot-accounts
here="$(cd "$(dirname "$0")" && pwd)"

output() { "$aws_cli" cloudformation describe-stacks --stack-name "$pilot" --query "Stacks[0].Outputs[?OutputKey=='$1'].OutputValue" --output text; }
current() { "$aws_cli" cloudformation describe-stacks --stack-name "$stack" --query "Stacks[0].Parameters[?ParameterKey=='$1'].ParameterValue" --output text 2>/dev/null || true; }

api_url="$(output ApiUrl)"
api_id="${api_url#https://}"; api_id="${api_id%%.*}"
authorizer="$("$aws_cli" apigatewayv2 get-authorizers --api-id "$api_id" --query "Items[?Name=='PilotAccessToken'].AuthorizerId" --output text)"
pool="$(output UserPoolId)"
# Keep the image and subnet the host already has, so an update never replaces it.
ami="$(current WindowsAmi)"
if [ -z "$ami" ] || [ "$ami" = None ]; then
  ami="$("$aws_cli" ssm get-parameter --name /aws/service/ami-windows-latest/Windows_Server-2022-English-Full-Base --query Parameter.Value --output text)"
fi
vpc="$("$aws_cli" ec2 describe-vpcs --filters Name=is-default,Values=true --query 'Vpcs[0].VpcId' --output text)"
subnet="$(current SubnetId)"
if [ -z "$subnet" ] || [ "$subnet" = None ]; then
  subnet="$("$aws_cli" ec2 describe-subnets --filters Name=default-for-az,Values=true --query 'sort_by(Subnets,&AvailabilityZone)[0].SubnetId' --output text)"
fi

# The host fetches its launcher at every boot, so it must be in place before the instance first starts.
"$aws_cli" s3 cp "$here/host/Start-DuelServer.ps1" "s3://$bucket/deployments/canyon-duel/host/Start-DuelServer.ps1" --only-show-errors
packaged="$(mktemp -d)/canyon-duel.yaml"
"$aws_cli" cloudformation package --template-file "$here/template.yaml" --s3-bucket "$bucket" \
  --s3-prefix deployments/canyon-duel/stack --output-template-file "$packaged" >/dev/null
"$aws_cli" cloudformation deploy --template-file "$packaged" --stack-name "$stack" \
  --capabilities CAPABILITY_IAM --no-fail-on-empty-changeset --parameter-overrides \
  BucketName="$bucket" PilotApiId="$api_id" PilotAuthorizerId="$authorizer" PilotUserPoolId="$pool" \
  WindowsAmi="$ami" VpcId="$vpc" SubnetId="$subnet"
"$aws_cli" cloudformation describe-stacks --stack-name "$stack" --query 'Stacks[0].Outputs[].[OutputKey,OutputValue]' --output text
