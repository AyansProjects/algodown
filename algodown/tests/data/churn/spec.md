---
project: customer_churn
version: 0.1
---

# Not in this release

Customer churn. This design fixture is expected to fail the remote-source check.
See the [grammar test](../../grammar.sh).

## Data: customers

One row per customer, exported nightly from the billing system.

- source: `data/customers.csv`
- source on spark: `main.crm.customers`

| column          | type   | rule                          |
|-----------------|--------|-------------------------------|
| customer_id     | text   | required                      |
| signup_date     | time   | required                      |
| plan            | text   | one of basic, standard, premium |
| region          | text   | required                      |
| monthly_fee     | number | >= 0                          |
| support_tickets | int    | >= 0                          |
| usage_hours     | number | >= 0                          |
| last_login_days | int    | 0..365                        |
| churned         | text   | one of yes, no                |

Cleaning and features:

- fill `support_tickets` with `0`
- add `signup_month` = `month(signup_date)`
- add `inactive` = `last_login_days > 30`
- add `tickets_per_hour` = `support_tickets / usage_hours`
- add `fee_per_hour` = `monthly_fee / (usage_hours + 1)`

## Model: churn_automl

FLAML picks the model; `plan` and `region` are text, so they're treated as categories.

- predict `churned` from **customers**
- features: `plan`, `region`, `monthly_fee`, `support_tickets`, `usage_hours`, `inactive`, `tickets_per_hour`, `fee_per_hour`, `signup_month`
- task: classification
- engine: flaml
- budget: 20s
- metric: accuracy
- holdout: 20%

## API

- `POST /predict/churn` → **churn_automl**

## Webhook: at_risk

The account team wants to call premium customers before they cancel.

When **churn_automl** predicts `prediction == 'yes' and plan == 'premium'`:

- POST to `env.ALERT_URL`
- retry 2 times, backoff 1s
