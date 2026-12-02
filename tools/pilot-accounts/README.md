# Pilot accounts

One Cognito user pool, HTTP API, Lambda function and private project S3 bucket serve all pilots. A pilot has a Cognito user and, after their first save, one encrypted S3 key at `pilots/<Cognito sub>/bay.json`. Usage is billed through these shared services. The deployment ZIPs live in the same bucket under `deployments/pilot-accounts/`.

## Deploy

Run these commands in Bash or WSL from the repository root with AWS CLI v2. Set `SWITCHYARD_BUCKET` to the existing private project bucket and select its region in the active AWS CLI profile or environment. Deployments reuse that bucket and the named stack.

```bash
project_bucket="${SWITCHYARD_BUCKET:?Set SWITCHYARD_BUCKET to the project bucket name}"
pilot_region="${AWS_REGION:-${AWS_DEFAULT_REGION:-$(aws configure get region)}}"
: "${pilot_region:?Configure the bucket region for the AWS CLI}"
packaged_template="$(mktemp -d)/pilot-accounts.yaml"

aws cloudformation package \
  --template-file tools/pilot-accounts/template.yaml \
  --s3-bucket "$project_bucket" --s3-prefix deployments/pilot-accounts \
  --output-template-file "$packaged_template" --region "$pilot_region"

aws cloudformation deploy \
  --template-file "$packaged_template" --stack-name switchyard-pilot-accounts \
  --capabilities CAPABILITY_IAM --parameter-overrides BucketName="$project_bucket" \
  --no-fail-on-empty-changeset --region "$pilot_region"

aws cloudformation describe-stacks \
  --stack-name switchyard-pilot-accounts --region "$pilot_region" \
  --query 'Stacks[0].Outputs[].[OutputKey,OutputValue]' --output table
```

Use the public stack outputs `Region`, `UserPoolClientId` and `ApiUrl` for `Region`, `ClientId` and `ApiUrl` respectively under `[Switchyard.PilotAccounts]` in `Config/DefaultGame.ini`. Wrap the HTTPS URL in double quotes so Unreal reads the full address. The stack also outputs `UserPoolId` for the operator. AWS IAM keys stay with the operator. The game registers pilots through the public Cognito client with email, password and a 2–32-character callsign in `preferred_username`. Pilots confirm the emailed code, then sign in using `USER_PASSWORD_AUTH`.

## Bay requests

Both requests send `Authorization: Bearer <Cognito access token>` to the API. Gateway checks the pool, client and `aws.cognito.signin.user.admin` scope. The Lambda chooses the S3 key from the verified subject.

| Request | Result |
| --- | --- |
| `GET /bay` | Returns `{"revision":0,"bay":""}` before the first save, then the current revision and the saved INI text. |
| `GET /bay?capabilities=1` | Also returns `supportsBayNames` when the service accepts the optional `CallName` field on an owned fit. Clients talking to an earlier service store names in that pilot’s local profile. |
| `PUT /bay` with `{"revision":0,"bay":"[Switchyard.MechBay.Inventory]\nVersion=1\n"}` | Supply the revision from GET. The first save returns `{"revision":1}`. Each successful update increments it. On HTTP 409, fetch the server copy before resolving the conflict. |

The first write uses S3 `If-None-Match: *`. An update checks the expected revision and writes with `If-Match` on that object's ETag. Concurrent saves from the same revision produce one winner. The limit is 256 KiB of UTF-8 INI after JSON decoding. The allowlist covers mech inventory, individual fits and starter loadouts, including native metadata comments and inventory array operations. Currency and unrelated settings return HTTP 400. Empty INI clears the bay at the next revision. [S3 conditional writes](https://docs.aws.amazon.com/AmazonS3/latest/userguide/conditional-writes.html)

Run the offline regression checks with Python 3.11 or later and boto3 installed.

```bash
python -B -m unittest discover -s tools/pilot-accounts -p 'test_*.py' -v
```
