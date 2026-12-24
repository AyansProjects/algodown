---
project: classes
---

# Classes and records

A **class** declares fields in a table and gives each method a heading.
Here a bank account records deposits and withdrawals. Its constructor checks
the field rules when the account opens.

A **record** holds a fixed value. Two money amounts are equal when their cents
and currency match. Adding them produces another record.

## Class: BankAccount

| field | type | default | rule |
|---|---|---|---|
| owner | text | | required |
| balance | number | 0.0 | >= 0 |
| history | list of numbers | [] | |

### deposit

| input | type |
|---|---|
| amount | number |

Gives nothing.

1. Increase the *balance* of *self* by *amount*.
2. Append *amount* to the *history* of *self*.

### withdraw

| input | type |
|---|---|
| amount | number |

Gives true or false.

1. If *amount* > the *balance* of *self*, return false.
2. Decrease the *balance* of *self* by *amount*.
3. Append -*amount* to the *history* of *self*.
4. Return true.

### statement

Gives text.

1. Let *count* be the length of the *history* of *self*.
2. Return "{the *owner* of *self*}: {the *balance* of *self* to 2 decimal places} after {*count*} transactions".

### opening

It is static.

| input | type |
|---|---|
| owner | text |
| first deposit | number |

Gives a BankAccount.

1. Let *account* be BankAccount(*owner*).
2. Call *account*.deposit(*first deposit*).
3. Return *account*.

## Record: Money

| field | type | rule |
|---|---|---|
| cents | whole number | >= 0 |
| currency | text | one of "EUR", "USD" |

### `__add__`

| input | type |
|---|---|
| other | Money |

Gives a Money.

1. If the *currency* of *other* ≠ the *currency* of *self*:
   1. Stop with the error "can't add different currencies".
2. Return Money(the *cents* of *self* + the *cents* of *other*, the *currency* of *self*).

### show

Gives text.

1. Let *amount* be the *cents* of *self*.
2. Return "{⌊*amount* / 100⌋}.{⌊(*amount* mod 100) / 10⌋}{*amount* mod 10} {the *currency* of *self*}".

## Main

1. Let *account* be BankAccount.opening("Ada", 100.0).
2. Call *account*.deposit(25.5).
3. Let *ok* be *account*.withdraw(500.0).
4. Print *ok*, *account*.statement().
5. Print the *history* of *account*.
6. Let *a* be Money(1250, "EUR").
7. Let *b* be Money(399, "EUR").
8. Let *total* be *a* + *b*.
9. Print *total*, *total*.show(), *total* = Money(1649, "EUR").

## Output

Expected output

```text
False Ada: 125.50 after 2 transactions
[100.0, 25.5]
Money(cents=1649, currency='EUR') 16.49 EUR True
```
