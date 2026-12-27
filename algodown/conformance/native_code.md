---
project: native_code
---

# Native sections: the same function written in each language

## Native: legacy

`checksum` comes from an old library; each language has its own version.

```algodown
def checksum(text: str) -> int: ...
def scale(xs: list[float], k: float) -> list[float]: ...
```

```python
def checksum(text: str) -> int:
    total = 0
    for ch in text:
        total = (total * 31 + ord(ch)) % 1000003
    return total

def scale(xs: list[float], k: float) -> list[float]:
    return [x * k for x in xs]
```


```rust
pub fn checksum(text: &str) -> i64 {
    let mut total: i64 = 0;
    for ch in text.chars() { total = (total * 31 + ch as i64) % 1000003; }
    total
}
pub fn scale(xs: &[f64], k: f64) -> Vec<f64> { xs.iter().map(|x| x * k).collect() }
```

```go
import "strings"

func checksum(text string) int64 {
	var total int64 = 0
	for _, ch := range strings.TrimSpace(text) {
		total = (total*31 + int64(ch)) % 1000003
	}
	return total
}

func scale(xs []float64, k float64) []float64 {
	out := make([]float64, 0, len(xs))
	for _, x := range xs {
		out = append(out, x*k)
	}
	return out
}
```

```cpp
int64_t checksum(const std::string& text) {
    int64_t total = 0;
    for (unsigned char ch : text) total = (total * 31 + ch) % 1000003;
    return total;
}
std::vector<double> scale(const std::vector<double>& xs, double k) {
    std::vector<double> out;
    for (double x : xs) out.push_back(x * k);
    return out;
}
```

```c
static int64_t checksum(mdc_str* text) {
    int64_t total = 0;
    for (int64_t i = 0; i < text->len; i++) total = (total * 31 + (unsigned char)text->data[i]) % 1000003;
    return total;
}
static mdc_list* scale(mdc_list* xs, double k) {
    mdc_list* out = mdc_list_new();
    for (int64_t i = 0; i < xs->len; i++) mdc_list_append(out, mdc_float(mdc_list_get(xs, i).f * k));
    return out;
}
```

```java
import java.util.stream.IntStream;

static long checksum(String text) {
    long total = 0;
    for (int ch : text.codePoints().toArray()) total = (total * 31 + ch) % 1000003;
    return total;
}
static ArrayList<Double> scale(ArrayList<Double> xs, double k) {
    ArrayList<Double> out = new ArrayList<>();
    for (double x : xs) out.add(x * k);
    return out;
}
```

```csharp
using System.Linq;

public static long checksum(string text) {
    long total = 0;
    foreach (char ch in text) total = (total * 31 + ch) % 1000003;
    return total;
}
public static List<double> scale(List<double> xs, double k) => xs.Select(x => x * k).ToList();
```

```swift
func checksum(_ text: String) -> Int {
    var total = 0
    for u in text.unicodeScalars { total = (total * 31 + Int(u.value)) % 1000003 }
    return total
}
func scale(_ xs: [Double], _ k: Double) -> [Double] { xs.map { $0 * k } }
```

```typescript
function checksum(text: string): bigint {
    let total = 0n;
    for (const ch of text) total = (total * 31n + BigInt(ch.codePointAt(0)!)) % 1000003n;
    return total;
}
function scale(xs: number[], k: number): number[] { return xs.map(x => x * k); }
```

```javascript
function checksum(text) {
    let total = 0n;
    for (const ch of text) total = (total * 31n + BigInt(ch.codePointAt(0))) % 1000003n;
    return total;
}
function scale(xs, k) { return xs.map(x => x * k); }
```

```ruby
def checksum(text)
  text.each_char.reduce(0) { |total, ch| (total * 31 + ch.ord) % 1000003 }
end

def scale(xs, k)
  xs.map { |x| x * k }
end
```

```php
function checksum($text)
{
    $total = 0;
    foreach (preg_split('//u', $text, -1, PREG_SPLIT_NO_EMPTY) as $ch) $total = ($total * 31 + mb_ord($ch)) % 1000003;
    return $total;
}

function scale($xs, $k) { return new \Mdc\MdcList(array_map(fn($x) => $x * $k, $xs->a)); }
```

```lua
function checksum(text)
  local total = 0
  for _, ch in utf8.codes(text) do total = (total * 31 + ch) % 1000003 end
  return total
end

function scale(xs, k) return mdc.map(xs, function(x) return x * k end) end
```

```perl
sub checksum {
    my ($text) = @_;
    my $total = 0;
    $total = ($total * 31 + ord($_)) % 1000003 for split //, $text;
    return $total;
}

sub scale { my ($xs, $k) = @_; return [map { $_ * $k } @$xs] }
```

```kotlin
fun checksum(text: String): Long {
    var total = 0L
    for (ch in text) total = (total * 31 + ch.code) % 1000003
    return total
}

fun scale(xs: MutableList<Double>, k: Double): MutableList<Double> = xs.map { it * k }.toMutableList()
```

```scala
def checksum(text: String): Long = text.foldLeft(0L)((total, ch) => (total * 31 + ch.toLong) % 1000003)

def scale(xs: mutable.ArrayBuffer[Double], k: Double): mutable.ArrayBuffer[Double] = xs.map(_ * k)
```

```dart
int checksum(String text) {
  var total = 0;
  for (final ch in text.runes) {
    total = (total * 31 + ch) % 1000003;
  }
  return total;
}

List<double> scale(List<double> xs, double k) => [for (final x in xs) x * k];
```

```r
checksum <- function(text) {
  total <- 0
  for (code in utf8ToInt(text)) total <- (total * 31 + code) %% 1000003
  total
}

scale <- function(xs, k) mdc_new_list(lapply(mdc_items(xs), function(x) x * k))
```

```julia
function checksum(text)
    total = 0
    for ch in text
        total = (total * 31 + Int(ch)) % 1000003
    end
    return total
end

scale(xs, k) = [x * k for x in xs]
```

```powershell
function checksum([string]$text) {
    $total = 0L
    foreach ($ch in $text.ToCharArray()) { $total = ($total * 31 + [int]$ch) % 1000003 }
    return $total
}

function scale($xs, [double]$k) {
    $out = [System.Collections.Generic.List[object]]::new()
    foreach ($x in $xs) { $out.Add($x * $k) }
    return ,$out
}
```

```matlab
function total = checksum(text)
    total = int64(0);
    for ch = double(text)
        total = mod(total * 31 + ch, 1000003);
    end
end

function out = scale(xs, k)
    out = MdcList(cellfun(@(x) x * k, xs.items, 'UniformOutput', false));
end
```

```gdscript
static func checksum(text: String) -> int:
	var total := 0
	for ch in text:
		total = (total * 31 + ch.unicode_at(0)) % 1000003
	return total

static func scale(xs: Array, k: float) -> Array:
	return xs.map(func(x): return x * k)
```

```bash
# arguments and results are Algodown values: i42, f2.5, shello, h7 (a list), ...
checksum() {
  local text=${1:1} total=0 i code
  for ((i = 0; i < ${#text}; i++)); do
    printf -v code '%d' "'${text:i:1}"
    total=$(( (total * 31 + code) % 1000003 ))
  done
  REPLY=i$total
}

scale() {
  local xs=$1 k=$2 x items=() out=()
  mdc_items_into "$xs" items
  for x in "${items[@]}"; do
    mdc_f '*' "$x" "$k"
    out+=("$REPLY")
  done
  mdc_list "${out[@]}"
}
```

```objc
static long long checksum(NSString *text) {
    long long total = 0;
    NSData *data = [text dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
    const uint32_t *chars = data.bytes;
    for (NSUInteger i = 0; i < data.length / 4; i++) total = (total * 31 + chars[i]) % 1000003;
    return total;
}

static MdcList *scale(MdcList *xs, double k) {
    MdcList *out = [MdcList new];
    for (NSNumber *x in xs.snapshot) [out append:@(x.doubleValue * k)];
    return out;
}
```

```zig
fn checksum(text: []const u8) i64 {
    var total: i64 = 0;
    var it = std.unicode.Utf8View.initUnchecked(text).iterator();
    while (it.nextCodepoint()) |ch| total = @mod(total * 31 + ch, 1000003);
    return total;
}

fn scale(xs: *mdc.List, k: f64) *mdc.List {
    const out = mdc.List.new();
    for (xs.items) |x| out.append(.{ .float = x.float * k });
    return out;
}
```

```mojo
def checksum(text: String) -> Int:
    var total = 0
    for ch in text.codepoints():
        total = (total * 31 + Int(ch.to_u32())) % 1000003
    return total


def scale(xs: mdc.MdcList, k: Float64) -> mdc.MdcList:
    var out = mdc.MdcList()
    for x in xs.snapshot():
        out.append(box(x.float() * k))
    return out
```

## Main

```algodown
print(checksum("hello"))
print(scale([1.0, 2.5], 2.0))
```
