---
project: string_algorithms
---

# Strings

Find both occurrences of “abra” in “abracadabra”. The simple search tries
each possible start. Knuth–Morris–Pratt (KMP) remembers how much of a
match it can reuse. Both report zero-based offsets. In the steps below,
the first character is item 1.

## Constants

- LOWER: str = "abcdefghijklmnopqrstuvwxyz"

## Functions

### reverse words

| input | type |
|---|---|
| sentence | text |

Gives text.

> Split on whitespace and put the words back together in reverse order.

1. Let *words* be *sentence*.split().
2. Reverse *words*.
3. Return " ".join(*words*).

### letters only

| input | type |
|---|---|
| text | text |

Gives text.

> Keep the letters a through z so spaces, punctuation and capitalisation do not affect comparisons.

1. Let *result* be "".
2. For each *letter* in *text*.lower():
   1. If *letter* is in *LOWER*, increase *result* by *letter*.
3. Return *result*.

### is palindrome

| input | type |
|---|---|
| text | text |

Gives true or false.

> Walk inwards from both ends. One unequal pair rules out a palindrome.

1. Let *word* be letters only(*text*).
2. Let *left* be 1.
3. Let *right* be the length of *word*.
4. While *left* < *right*:
   1. If item *left* of *word* ≠ item *right* of *word*, return false.
   2. Increase *left* by 1.
   3. Decrease *right* by 1.
5. Return true.

### is anagram

| input | type |
|---|---|
| first | text |
| second | text |

Gives true or false.

> Add one for each letter in the first phrase and subtract one for each in the second. Every count must finish at zero.

1. Let *counts*, table from text to whole number, be {}.
2. For each *letter* in letters only(*first*):
   1. Set the value for *letter* in *counts* to *counts*.get(*letter*, 0) + 1.
3. For each *letter* in letters only(*second*):
   1. Set the value for *letter* in *counts* to *counts*.get(*letter*, 0) - 1.
4. For each *count* in *counts*.values():
   1. If *count* ≠ 0, return false.
5. Return true.

### find all

| input | type |
|---|---|
| text | text |
| pattern | text |

Gives a list of whole numbers.

> Slide a window the width of the pattern along the text. Advance by one character so matches can overlap.

1. Let *matches*, list of whole numbers, be [].
2. Let *width* be the length of *pattern*.
3. Let *last* be the length of *text* - *width* + 1.
4. For *start* from 1 to *last*:
   1. Let *end* be *start* + *width* - 1.
   2. If items *start* to *end* of *text* = *pattern*:
      1. Append *start* - 1 to *matches*.
5. Return *matches*.

### prefix function

| input | type |
|---|---|
| pattern | text |

Gives a list of whole numbers.

> For each prefix, find the length of its longest proper prefix that is also a suffix. For “ababa”, the answer at the last character is 3 because “aba” occurs at both ends.

1. Let *n* be the length of *pattern*.
2. Let *lengths* be *n* copies of 0.
3. Let *k* be 0.
4. For *i* from 2 to *n*:
   1. Let *next* be *k* + 1.
   2. While *k* > 0 and item *i* of *pattern* ≠ item *next* of *pattern*:
      1. Set *k* to item *k* of *lengths*.
      2. Set *next* to *k* + 1.
   3. If item *i* of *pattern* = item *next* of *pattern*, increase *k* by 1.
   4. Set item *i* of *lengths* to *k*.
5. Return *lengths*.

### kmp search

| input | type |
|---|---|
| text | text |
| pattern | text |

Gives a list of whole numbers.

> Use the prefix lengths to resume a partial match without stepping backwards in the text. Together with preprocessing, the work is linear in the combined length.

1. Let *width* be the length of *pattern*.
2. If *width* = 0, return find all(*text*, *pattern*).
3. Let *lengths* be prefix function(*pattern*).
4. Let *matches*, list of whole numbers, be [].
5. Let *k* be 0.
6. For *i* from 1 to the length of *text*:
   1. Let *next* be *k* + 1.
   2. While *k* > 0 and item *i* of *text* ≠ item *next* of *pattern*:
      1. Set *k* to item *k* of *lengths*.
      2. Set *next* to *k* + 1.
   3. If item *i* of *text* = item *next* of *pattern*, increase *k* by 1.
   4. If *k* = *width*:
      1. Append *i* - *k* to *matches*.
      2. Set *k* to item *k* of *lengths*.
7. Return *matches*.

### encode runs

| input | type |
|---|---|
| text | text |

Gives text.

> Write each letter followed by its repeat count. For example, “aaabcc” becomes “a3b1c2”. Use input without digits.

1. If the length of *text* = 0, return "".
2. Let *result* be "".
3. Let *current* be item 1 of *text*.
4. Let *count* be 0.
5. For each *letter* in *text*:
   1. If *letter* = *current*:
      1. Increase *count* by 1.
   2. Otherwise:
      1. Increase *result* by "{*current*}{*count*}".
      2. Set *current* to *letter*.
      3. Set *count* to 1.
6. Return "{*result*}{*current*}{*count*}".

### decode runs

| input | type |
|---|---|
| text | text |

Gives text.

> Read all digits after each letter so a run can contain ten or more copies.

1. Let *result* be "".
2. Let *i* be 1.
3. While *i* ≤ the length of *text*:
   1. Let *letter* be item *i* of *text*.
   2. Increase *i* by 1.
   3. Let *digits* be "".
   4. While *i* ≤ the length of *text* and item *i* of *text* is in "0123456789":
      1. Increase *digits* by item *i* of *text*.
      2. Increase *i* by 1.
   5. Let *count* be *digits* as a whole number.
   6. Increase *result* by *letter* × *count*.
4. Return *result*.

### caesar

| input | type |
|---|---|
| text | text |
| k | whole number |

Gives text.

> Shift each letter by *k* places around the alphabet. Keep the original case and punctuation.

1. Let *result* be "".
2. For each *letter* in *text*:
   1. Let *lower* be *letter*.lower().
   2. Let *at* be *LOWER*.find(*lower*).
   3. If *at* < 0:
      1. Increase *result* by *letter*.
   4. Otherwise:
      1. Let *position* be ((*at* + *k*) mod 26) + 1.
      2. Let *shifted* be item *position* of *LOWER*.
      3. If *letter* ≠ *lower*, set *shifted* to *shifted*.upper().
      4. Increase *result* by *shifted*.
3. Return *result*.

### longest common prefix

| input | type |
|---|---|
| words | list of text |

Gives text.

> Begin with the first word. Shorten it until every word so far begins with it.

1. If the length of *words* = 0, return "".
2. Let *prefix* be item 1 of *words*.
3. For each *word* in *words*:
   1. While not *word*.startswith(*prefix*):
      1. Set *prefix* to all but the last 1 items of *prefix*.
4. Return *prefix*.

### word frequencies

| input | type |
|---|---|
| text | text |

Gives a list of pairs of text and whole number.

> Start in alphabetical order so the stable sort keeps tied words in that order.

1. Let *counts*, table from text to whole number, be {}.
2. For each *token* in *text*.split():
   1. Let *word* be letters only(*token*).
   2. If the length of *word* > 0:
      1. Set the value for *word* in *counts* to *counts*.get(*word*, 0) + 1.
3. Let *totals* be a copy of *counts*.
4. Let *names* be sorted(*totals*.keys()).
5. Set *names* to sorted(*names*, key = the function that maps *name* to the value for *name* in *totals*, reverse = true).
6. Let *pairs*, list of pairs of text and whole number, be [].
7. For each *name* in *names*:
   1. Append (*name*, the value for *name* in *totals*) to *pairs*.
8. Return *pairs*.

## Main

1. Print reverse words("the quick brown fox").
2. Print "palindromes:", is palindrome("A man, a plan, a canal: Panama!"), is palindrome("Hello").
3. Print "anagrams:", is anagram("Listen", "Silent"), is anagram("Dormitory", "dirty room"), is anagram("abc", "abd").
4. Let *text* be "abracadabra".
5. Print "'abra' in 'abracadabra' at", find all(*text*, "abra"), "and with KMP at", kmp search(*text*, "abra").
6. Print "prefix function of 'aabaaab':", prefix function("aabaaab").
7. Let *encoded* be encode runs("wwwwaaadexxxxxx").
8. Print "run-length:", *encoded*, "->", decode runs(*encoded*).
9. Let *shifted* be caesar("Hello, World!", 3).
10. Print "caesar:", *shifted*, "->", caesar(*shifted*, -3).
11. Print "common prefix:", longest common prefix(["interview", "internet", "interval"]).
12. Let *frequencies* be word frequencies("The cat and the hat. The END, and the end!").
13. Print "frequencies:", the first 4 items of *frequencies*.

## Output

Expected output

```text
fox brown quick the
palindromes: True False
anagrams: True True False
'abra' in 'abracadabra' at [0, 7] and with KMP at [0, 7]
prefix function of 'aabaaab': [0, 1, 0, 1, 2, 2, 3]
run-length: w4a3d1e1x6 -> wwwwaaadexxxxxx
caesar: Khoor, Zruog! -> Hello, World!
common prefix: inter
frequencies: [('the', 4), ('and', 2), ('end', 2), ('cat', 1)]
```
