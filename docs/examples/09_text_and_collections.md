---
project: text_and_collections
---

# Working with text and collections

Count how often each word occurs. Report the three most frequent words,
then compare the animals mentioned in the text with a set of known names.

## Functions

### words of

| input | type |
|---|---|
| text | text |

Gives a list of text.

1. Let *cleaned* be *text*.lower().
2. For each *mark* in [".", ",", "!", "?"]:
   1. Set *cleaned* to *cleaned*.replace(*mark*, " ").
3. Return *cleaned*.split().

### frequencies

| input | type |
|---|---|
| words | list of text |

Gives a table from text to whole number.

1. Let *counts*, table from text to whole number, be {}.
2. For each *word* in *words*:
   1. Let *previous* be *counts*.get(*word*, 0).
   2. Set the value for *word* in *counts* to *previous* + 1.
3. Return *counts*.

### top

| input | type |
|---|---|
| counts | table from text to whole number |
| n | whole number |

Gives a list of text.

> Sort alphabetically first. The second sort keeps tied words in that order.

1. Let *names* be sorted(*counts*.keys()).
2. Set *names* to sorted(*names*, key = the function that maps *word* to the value for *word* in *counts*, reverse = true).
3. Return the first *n* items of *names*.

## Main

1. Let *text* be "The cat sat. The cat ran! Did the dog see the cat? No, the dog slept.".
2. Let *words* be words of(*text*).
3. Let *counts* be frequencies(*words*).
4. Let *seen* be set(*words*).
5. Print the length of *words*, "words,", the length of *seen*, "different".
6. For each *word* in top(*counts*, 3):
   1. Print "{*word*}: {the value for *word* in *counts*}".
7. Let *long words* be the list of *word* for each *word* in sorted(*seen*) where the length of *word* > 3.
8. Print *long words*.
9. Let *opening* be the list of *word*.upper() for each *word* in the first 4 items of *words*.
10. Print " ".join(*opening*), "...".
11. Let *animals* be {"cat", "dog", "bird"}.
12. Print sorted(*animals* ∩ *seen*), sorted(*animals* ∖ *seen*).
13. Print *text*.count("the"), *text*.find("dog"), *text*.startswith("The").

## Output

Expected output

```text
16 words, 9 different
the: 5
cat: 3
dog: 2
['slept']
THE CAT SAT THE ...
['cat', 'dog'] ['bird']
3 34 True
```
