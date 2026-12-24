---
project: input_output
---

# Input, arguments and files

Reads standard input a line at a time, shows the words given after the program's name, writes text files and
reads them back, and finally reads a file that isn't there, which stops the program. The harness feeds
`input_output.in` to standard input and passes the lines of `input_output.args` as arguments; the program runs
in its own folder, so the files it writes land there. One of the input lines ends in `\r\n`, as a file saved on
Windows does, and the last one has no newline.

## Functions

### show line

| input | type         |
|-------|--------------|
| n     | whole number |
| line  | text         |

Gives text.

1. Return "{*n*}: [{*line*}] has {the length of *line*} characters".

## Main

1. Let *count* be 0.
2. Let *line* be the next line of input.
3. While *line* is not nothing:
   1. Increase *count* by 1.
   2. Print show line(*count*, *line*).
   3. Set *line* to the next line of input.
4. Print "after the end:", the next line of input.
5. Let *words* be the program arguments.
6. Print the length of *words*, *words*.
7. Let *notes* be "naïve notes.txt".
8. Write "first\nsecond\r\nno newline at the end" to the file *notes*.
9. Let *text* be the text of the file *notes*.
10. Print the length of *text*, *text*.split("\n").
11. Write "replaced, ü 日本 😀\n" to the file *notes*.
12. Print (the text of the file *notes*).split("\n").
13. Write "" to the file "empty.txt".
14. Print "empty:", the length of (the text of the file "empty.txt").
15. Print the file *notes* exists, the file "missing.txt" exists, the file "missing.txt" does not exist.
16. Print "reading a missing file stops the program:".
17. Print the text of the file "missing.txt".
18. Print "not reached".
