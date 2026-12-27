#include "../../core/pack.h"
#include "../../core/util.h"

#include <float.h>

/* The R runtime, piece by piece (each emitted only where the program uses it), in chunks that stay
 * under the 4095 characters C11 promises for a string literal. */
static const char *const R_BIG_CORE[] = {
        "# Exact ints: a whole double below 2^53, past it an md_big (a sign and base-10^7 digits), so no int loses digits.\n"
        "# A magnitude is a little-endian vector of base-10^7 digits with no leading zero (0 is numeric(0)): a product of\n"
        "# two digits plus a carry stays below 2^53, so double arithmetic on the digits is exact.\n"
        "md_m_strip <- function(r) {\n"
        "  w <- which(r != 0)\n"
        "  if (length(w) == 0) numeric(0) else r[seq_len(w[length(w)])]\n"
        "}\n"
        "\n"
        "md_m_carry <- function(r) {\n"
        "  repeat {\n"
        "    c <- r %/% 1e7\n"
        "    if (!any(c != 0)) return(r)\n"
        "    r <- c(r - c * 1e7, 0) + c(0, c)\n"
        "  }\n"
        "}\n"
        "\n"
        "md_m_cmp <- function(a, b) {\n"
        "  if (length(a) != length(b)) return(if (length(a) < length(b)) -1 else 1)\n"
        "  w <- which(a != b)\n"
        "  if (length(w) == 0) return(0)\n"
        "  i <- w[length(w)]\n"
        "  if (a[i] < b[i]) -1 else 1\n"
        "}\n"
        "\n"
        "md_m_add <- function(a, b) {\n"
        "  n <- max(length(a), length(b))\n"
        "  md_m_strip(md_m_carry(c(a, numeric(n - length(a))) + c(b, numeric(n - length(b)))))\n"
        "}\n"
        "\n"
        "# a - b, for a >= b\n"
        "md_m_sub <- function(a, b) {\n"
        "  r <- a - c(b, numeric(length(a) - length(b)))\n"
        "  repeat {\n"
        "    borrow <- r < 0\n"
        "    if (!any(borrow)) break\n"
        "    r <- r + borrow * 1e7 - c(0, borrow[-length(borrow)])\n"
        "  }\n"
        "  md_m_strip(r)\n"
        "}\n"
        "\n"
        "md_m_mul_small <- function(a, k) if (k == 0) numeric(0) else md_m_strip(md_m_carry(a * k))\n"
        "\n"
        "md_m_mul <- function(a, b) {\n"
        "  if (length(a) == 0 || length(b) == 0) return(numeric(0))\n"
        "  if (length(a) < length(b)) {\n"
        "    t <- a\n"
        "    a <- b\n"
        "    b <- t\n"
        "  }\n"
        "  r <- numeric(length(a) + length(b))\n"
        "  for (j in seq_along(b)) {\n"
        "    if (b[j] != 0) {\n"
        "      at <- j:(j + length(a) - 1)\n"
        "      r[at] <- r[at] + b[j] * a\n"
        "    }\n"
        "    if (j %% 64 == 0) r <- md_m_carry(r)\n"
        "  }\n"
        "  md_m_strip(md_m_carry(r))\n"
        "}\n"
        "\n"
        "md_m_top <- function(x) {\n"
        "  n <- length(x)\n"
        "  x[n] * 1e14 + (if (n > 1) x[n - 1] * 1e7 else 0) + (if (n > 2) x[n - 2] else 0)\n"
        "}\n"
        "\n"
        "# list(q = a %/% b, r = a %% b) for magnitudes, b > 0: long division, one base-10^7 digit at a time\n"
        "md_m_divmod <- function(a, b) {\n"
        "  if (md_m_cmp(a, b) < 0) return(list(q = numeric(0), r = a))\n"
        "  q <- numeric(length(a))\n"
        "  if (length(b) == 1) {\n"
        "    r <- 0\n"
        "    for (i in length(a):1) {\n"
        "      current <- r * 1e7 + a[i]\n"
        "      q[i] <- current %/% b\n"
        "      r <- current - q[i] * b\n"
        "    }\n"
        "    return(list(q = md_m_strip(q), r = md_m_strip(r)))\n"
        "  }\n"
        "  r <- numeric(0)\n"
        "  top <- md_m_top(b)\n"
        "  for (i in length(a):1) {\n"
        "    r <- if (length(r) > 0 || a[i] != 0) c(a[i], r) else numeric(0)\n"
        "    if (length(r) < length(b) || md_m_cmp(r, b) < 0) next\n"
        "    t <- min(floor(md_m_top(r) / top * (if (length(r) > length(b)) 1e7 else 1)), 1e7 - 1)\n"
        "    p <- md_m_mul_small(b, t)\n"
        "    while (md_m_cmp(p, r) > 0) {\n"
        "      t <- t - 1\n"
        "      p <- md_m_sub(p, b)\n"
        "    }\n"
        "    r <- md_m_sub(r, p)\n"
        "    while (md_m_cmp(r, b) >= 0) {\n"
        "      t <- t + 1\n"
        "      r <- md_m_sub(r, b)\n"
        "    }\n"
        "    q[i] <- t\n"
        "  }\n"
        "  list(q = md_m_strip(q), r = r)\n"
        "}\n"
        "\n"
        "md_m_value <- function(x) if (length(x) == 0) 0 else sum(x * 1e7^(seq_along(x) - 1))\n"
        "\n"
        "md_big_raw <- function(s, d) structure(list(s = s, d = d), class = \"md_big\")\n"
        "\n"
        "# The int with sign s and magnitude d: a double below 2^53, else an md_big.\n"
        "md_big_make <- function(s, d) {\n"
        "  d <- md_m_strip(d)\n"
        "  if (length(d) == 0) return(0)\n"
        "  if (length(d) <= 3) {\n"
        "    x <- md_m_value(d)\n"
        "    if (x < 9007199254740992) return(s * x)\n"
        "  }\n"
        "  md_big_raw(s, d)\n"
        "}\n"
        "\n",
        "md_big_parse <- function(text) {\n"
        "  negative <- startsWith(text, \"-\")\n"
        "  text <- sub(\"^[-+]?0*\", \"\", text)\n"
        "  n <- nchar(text)\n"
        "  if (n == 0) return(md_big_raw(1, numeric(0)))\n"
        "  ends <- seq(n, 1, by = -7)\n"
        "  md_big_raw(if (negative) -1 else 1, as.numeric(substring(text, pmax(ends - 6, 1), ends)))\n"
        "}\n"
        "\n"
        "# An int literal too large for a double.\n"
        "md_big <- function(text) {\n"
        "  b <- md_big_parse(text)\n"
        "  md_big_make(b$s, b$d)\n"
        "}\n"
        "\n"
        "md_as_big <- function(x) {\n"
        "  if (inherits(x, \"md_big\")) return(x)\n"
        "  m <- abs(x)\n"
        "  if (m >= 9007199254740992) return(md_big_parse(sprintf(\"%.0f\", x)))\n"
        "  d <- numeric(0)\n"
        "  while (m > 0) {\n"
        "    r <- m %% 1e7\n"
        "    d <- c(d, r)\n"
        "    m <- (m - r) / 1e7\n"
        "  }\n"
        "  md_big_raw(if (x < 0) -1 else 1, d)\n"
        "}\n"
        "\n"
        "md_big_text <- function(b) {\n"
        "  d <- b$d\n"
        "  n <- length(d)\n"
        "  if (n == 0) return(\"0\")\n"
        "  paste0(if (b$s < 0) \"-\" else \"\", sprintf(\"%.0f\", d[n]), paste(sprintf(\"%07.0f\", rev(d[-n])), collapse = \"\"))\n"
        "}\n"
        "\n"
        "md_big_signed_add <- function(sa, da, sb, db) {\n"
        "  if (sa == sb) return(md_big_make(sa, md_m_add(da, db)))\n"
        "  order <- md_m_cmp(da, db)\n"
        "  if (order == 0) return(0)\n"
        "  if (order > 0) md_big_make(sa, md_m_sub(da, db)) else md_big_make(sb, md_m_sub(db, da))\n"
        "}\n"
        "\n"
        "# Python's floor division and remainder: the remainder takes the divisor's sign.\n"
        "md_big_divmod <- function(a, b) {\n"
        "  a <- md_as_big(a)\n"
        "  b <- md_as_big(b)\n"
        "  qr <- md_m_divmod(a$d, b$d)\n"
        "  q <- qr$q\n"
        "  r <- qr$r\n"
        "  if (a$s != b$s && length(r) > 0) {\n"
        "    q <- md_m_add(q, 1)\n"
        "    r <- md_m_sub(b$d, r)\n"
        "  }\n"
        "  list(q = md_big_make(a$s * b$s, q), r = md_big_make(b$s, r))\n"
        "}\n"
        "\n"
        "md_big_cmp <- function(a, b) {\n"
        "  a <- md_as_big(a)\n"
        "  b <- md_as_big(b)\n"
        "  sa <- if (length(a$d) == 0) 0 else a$s\n"
        "  sb <- if (length(b$d) == 0) 0 else b$s\n"
        "  if (sa != sb) return(if (sa < sb) -1 else 1)\n"
        "  sa * md_m_cmp(a$d, b$d)\n"
        "}\n"
        "\n"
        "# Comparing a big int is exact; its arithmetic goes through md_add and the other helpers.\n"
        "Ops.md_big <- function(e1, e2) get(.Generic)(md_big_cmp(e1, e2), 0)\n"
        "\n"
        "md_add <- function(a, b) {\n"
        "  if (is.double(a) && is.double(b)) {\n"
        "    r <- a + b\n"
        "    if (abs(r) < 9007199254740992) return(r)\n"
        "  }\n"
        "  a <- md_as_big(a)\n"
        "  b <- md_as_big(b)\n"
        "  md_big_signed_add(a$s, a$d, b$s, b$d)\n"
        "}\n"
        "\n"
        "md_sub <- function(a, b) {\n"
        "  if (is.double(a) && is.double(b)) {\n"
        "    r <- a - b\n"
        "    if (abs(r) < 9007199254740992) return(r)\n"
        "  }\n"
        "  a <- md_as_big(a)\n"
        "  b <- md_as_big(b)\n"
        "  md_big_signed_add(a$s, a$d, -b$s, b$d)\n"
        "}\n"
        "\n"
        "md_mul <- function(a, b) {\n"
        "  if (is.double(a) && is.double(b)) {\n"
        "    r <- a * b\n"
        "    if (abs(r) < 9007199254740992) return(r + 0) # + 0: an int is never -0\n"
        "  }\n"
        "  a <- md_as_big(a)\n"
        "  b <- md_as_big(b)\n"
        "  md_big_make(a$s * b$s, md_m_mul(a$d, b$d))\n"
        "}\n"
        "\n"
        "md_neg <- function(a) if (is.double(a)) 0 - a else md_big_make(-a$s, a$d)\n"
        "\n"
        "md_int_text <- function(value) if (inherits(value, \"md_big\")) md_big_text(value) else sprintf(\"%.0f\", value)\n",
        NULL};

static const char *const R_EXACT_FLOAT[] = {
        "md_m_pow10 <- function(k) c(numeric(k %/% 7), 10^(k %% 7))\n"
        "\n"
        "md_pow2_cache <- new.env(parent = emptyenv())\n"
        "md_m_pow2 <- function(n) {\n"
        "  key <- as.character(n)\n"
        "  p <- md_pow2_cache[[key]]\n"
        "  if (!is.null(p)) return(p)\n"
        "  r <- 1\n"
        "  m <- n\n"
        "  while (m >= 20) {\n"
        "    r <- md_m_mul_small(r, 1048576)\n"
        "    m <- m - 20\n"
        "  }\n"
        "  r <- md_m_mul_small(r, 2^m)\n"
        "  assign(key, r, envir = md_pow2_cache)\n"
        "  r\n"
        "}\n"
        "\n"
        "# log2 of a magnitude, roughly\n"
        "md_m_log2 <- function(x) log2(md_m_top(x)) + (length(x) - 3) * log2(1e7)\n"
        "\n"
        "md_2p53 <- md_big_parse(\"9007199254740992\")$d\n"
        "md_2p54 <- md_big_parse(\"18014398509481984\")$d\n"
        "\n"
        "# The double nearest to num / den (magnitudes, den > 0), ties to even; lg2 is about log2(num / den).\n"
        "md_m_ratio_float <- function(num, den, lg2) {\n"
        "  if (length(num) == 0) return(0)\n"
        "  s <- max(floor(lg2) - 53, -1075)\n"
        "  repeat { # q = floor(num / den / 2^s) with 54 bits\n"
        "    qr <- if (s >= 0) md_m_divmod(num, md_m_mul(den, md_m_pow2(s))) else\n"
        "      md_m_divmod(md_m_mul(num, md_m_pow2(-s)), den)\n"
        "    if (s > -1075 && md_m_cmp(qr$q, md_2p53) < 0) {\n"
        "      s <- s - 1\n"
        "    } else if (md_m_cmp(qr$q, md_2p54) >= 0) {\n"
        "      s <- s + 1\n"
        "    } else {\n"
        "      break\n"
        "    }\n"
        "  }\n"
        "  q <- qr$q\n"
        "  low <- if (length(q) > 0) q[1] %% 2 else 0\n"
        "  m <- md_m_value(md_m_divmod(q, 2)$q)\n"
        "  if (low == 1 && (length(qr$r) > 0 || m %% 2 == 1)) m <- m + 1\n"
        "  m * 2^(s + 1)\n"
        "}\n"
        "\n"
        "md_float <- function(value) {\n"
        "  if (!inherits(value, \"md_big\")) return(value)\n"
        "  value$s * md_m_ratio_float(value$d, 1, md_m_log2(value$d))\n"
        "}\n",
        NULL};

static const char *const R_DECIMAL[] = {
        "md_p10 <- cumprod(c(1, rep(10, 22))) # 10^0 .. 10^22, all exact\n"
        "\n"
        "# The double nearest to the decimal D * 10^k (D a string of digits), ties to even. R's own reader is not\n"
        "# correctly rounded, so this uses exact integer arithmetic when the quick path can't.\n"
        "md_dec_to_float <- function(D, k) {\n"
        "  D <- sub(\"^0+\", \"\", D)\n"
        "  if (!nzchar(D)) return(0)\n"
        "  z <- nchar(D) - nchar(sub(\"0+$\", \"\", D))\n"
        "  if (z > 0) {\n"
        "    D <- substr(D, 1, nchar(D) - z)\n"
        "    k <- k + z\n"
        "  }\n"
        "  n <- nchar(D)\n"
        "  if (n <= 15 && k >= -22 && k <= 22) {\n"
        "    x <- as.numeric(D) # exact: fewer than 2^53\n"
        "    return(if (k >= 0) x * md_p10[k + 1] else x / md_p10[1 - k])\n"
        "  }\n"
        "  if (n + k > 310) return(Inf)\n"
        "  if (n + k < -330) return(0)\n"
        "  digits <- md_big_parse(D)$d\n"
        "  num <- if (k > 0) md_m_mul(digits, md_m_pow10(k)) else digits\n"
        "  den <- if (k < 0) md_m_pow10(-k) else 1\n"
        "  md_m_ratio_float(num, den, (log10(as.numeric(substr(D, 1, 15))) + max(n - 15, 0) + k) * log2(10))\n"
        "}\n"
        "\n"
        "# \"123.45\", \"-0.00\", \"1.5e-07\": a decimal printed by sprintf\n"
        "md_dec_parse <- function(text) {\n"
        "  negative <- startsWith(text, \"-\")\n"
        "  text <- sub(\"^[-+]\", \"\", text)\n"
        "  parts <- strsplit(text, \"e\", fixed = TRUE)[[1]]\n"
        "  e <- if (length(parts) > 1) as.numeric(parts[2]) else 0\n"
        "  mp <- strsplit(parts[1], \".\", fixed = TRUE)[[1]]\n"
        "  whole <- if (length(mp) > 0) mp[1] else \"\"\n"
        "  fraction <- if (length(mp) > 1) mp[2] else \"\"\n"
        "  x <- md_dec_to_float(paste0(whole, fraction), e - nchar(fraction))\n"
        "  if (negative) -x else x\n"
        "}\n"
        "\n"
        "md_roundtrips <- function(a, p) {\n"
        "  parts <- strsplit(sprintf(paste0(\"%.\", p, \"e\"), a), \"e\", fixed = TRUE)[[1]]\n"
        "  md_dec_to_float(sub(\".\", \"\", parts[1], fixed = TRUE), as.integer(parts[2]) - p) == a\n"
        "}\n"
        "\n"
        "# Python's repr: the shortest decimal that reads back as the same double.\n"
        "md_float_text <- function(value) {\n"
        "  if (is.nan(value)) return(\"nan\")\n"
        "  if (is.infinite(value)) return(if (value > 0) \"inf\" else \"-inf\")\n"
        "  if (value == 0) return(if (1 / value < 0) \"-0.0\" else \"0.0\")\n"
        "  a <- abs(value)\n"
        "  lo <- 0\n"
        "  hi <- 16 # 17 significant digits always read back\n"
        "  while (lo < hi) {\n"
        "    mid <- (lo + hi) %/% 2\n"
        "    if (md_roundtrips(a, mid)) hi <- mid else lo <- mid + 1\n"
        "  }\n"
        "  parts <- strsplit(sprintf(paste0(\"%.\", lo, \"e\"), a), \"e\", fixed = TRUE)[[1]]\n"
        "  digits <- sub(\"0+$\", \"\", sub(\".\", \"\", parts[1], fixed = TRUE))\n"
        "  if (!nzchar(digits)) digits <- \"0\"\n"
        "  point <- as.integer(parts[2]) + 1\n"
        "  n <- nchar(digits)\n"
        "  text <- if (point > -4 && point <= 16) {\n"
        "    if (point <= 0) {\n"
        "      paste0(\"0.\", strrep(\"0\", -point), digits)\n"
        "    } else if (point >= n) {\n"
        "      paste0(digits, strrep(\"0\", point - n), \".0\")\n"
        "    } else {\n"
        "      paste0(substr(digits, 1, point), \".\", substring(digits, point + 1))\n"
        "    }\n"
        "  } else {\n"
        "    e <- point - 1\n"
        "    paste0(if (n > 1) paste0(substr(digits, 1, 1), \".\", substring(digits, 2)) else digits,\n"
        "           \"e\", if (e < 0) \"-\" else \"+\", sprintf(\"%02d\", abs(e)))\n"
        "  }\n"
        "  if (value < 0) paste0(\"-\", text) else text\n"
        "}\n",
        NULL};

static const char *const R_PRINT[] = {
        "md_print <- function(...) cat(paste(c(...), collapse = \" \"), \"\\n\", sep = \"\")\n",
        NULL};

static const char *const R_BOOL_TEXT[] = {
        "md_bool_text <- function(value) if (value) \"True\" else \"False\"\n",
        NULL};

static const char *const R_FAILURE[] = {
        "md_failure <- function(message) {\n"
        "  flush(stdout())\n"
        "  cat(\"error: \", message, \"\\n\", sep = \"\", file = stderr())\n"
        "  quit(save = \"no\", status = 1, runLast = FALSE)\n"
        "}\n",
        NULL};

static const char *const R_LENGTH[] = {
        "md_length <- function(text) as.numeric(nchar(text, type = \"chars\"))\n",
        NULL};

static const char *const R_REPEAT[] = {
        "md_repeat <- function(text, count) if (count <= 0) \"\" else strrep(text, count)\n",
        NULL};

static const char *const R_FLOOR_DIVIDE[] = {
        "md_floor_divide <- function(a, b) {\n"
        "  if (b == 0) md_failure(\"integer division by zero\")\n"
        "  if (md_small(a, b)) return(a %/% b + 0)\n"
        "  md_big_divmod(a, b)$q\n"
        "}\n",
        NULL};

static const char *const R_MODULO[] = {
        "md_modulo <- function(a, b) {\n"
        "  if (b == 0) md_failure(\"integer modulo by zero\")\n"
        "  if (md_small(a, b)) return(a %% b + 0)\n"
        "  md_big_divmod(a, b)$r\n"
        "}\n",
        NULL};

static const char *const R_SMALL[] = {
        "md_small <- function(a, b) is.double(a) && is.double(b) && abs(a) < 9007199254740992 && abs(b) < 9007199254740992\n",
        NULL};

static const char *const R_FLOAT_DIVIDE[] = {
        "md_float_divide <- function(a, b) {\n"
        "  if (b == 0) md_failure(\"float division by zero\")\n"
        "  a / b\n"
        "}\n",
        NULL};

static const char *const R_FMOD[] = {
        "# C's fmod, exactly: take away the largest doubling of b that fits, which is always an exact subtraction.\n"
        "md_fmod <- function(a, b) {\n"
        "  if (is.nan(a) || is.nan(b) || is.infinite(a)) return(NaN)\n"
        "  if (is.infinite(b)) return(a)\n"
        "  r <- abs(a)\n"
        "  m <- abs(b)\n"
        "  while (r >= m) {\n"
        "    k <- m * 2^max(0, floor(log2(r)) - floor(log2(m)) - 1)\n"
        "    while (k > r) k <- k / 2\n"
        "    while (k * 2 <= r) k <- k * 2\n"
        "    r <- r - k\n"
        "  }\n"
        "  if (a < 0 || (a == 0 && 1 / a < 0)) -r else r\n"
        "}\n"
        "\n"
        "md_signed_zero <- function(x) if (x < 0 || (x == 0 && 1 / x < 0)) -0 else 0\n",
        NULL};

static const char *const R_FLOAT_FLOOR[] = {
        "md_float_floor <- function(a, b) {\n"
        "  if (b == 0) md_failure(\"float floor division by zero\")\n"
        "  r <- md_fmod(a, b)\n"
        "  if (is.nan(r)) return(r)\n"
        "  q <- (a - r) / b\n"
        "  if (r != 0 && (r < 0) != (b < 0)) q <- q - 1\n"
        "  if (q == 0) return(md_signed_zero(a / b))\n"
        "  whole <- floor(q)\n"
        "  if (q - whole > 0.5) whole + 1 else whole\n"
        "}\n",
        NULL};

static const char *const R_FLOAT_MODULO[] = {
        "md_float_modulo <- function(a, b) {\n"
        "  if (b == 0) md_failure(\"float modulo by zero\")\n"
        "  r <- md_fmod(a, b)\n"
        "  if (is.nan(r)) return(r)\n"
        "  if (r == 0) return(md_signed_zero(b))\n"
        "  if ((r < 0) != (b < 0)) r + b else r\n"
        "}\n",
        NULL};

static const char *const R_POWER[] = {
        "md_power <- function(base, exponent) {\n"
        "  if (exponent < 0) md_failure(\"negative exponent for an int power\")\n"
        "  result <- 1\n"
        "  while (exponent > 0) {\n"
        "    if (exponent %% 2 == 1) result <- md_mul(result, base)\n"
        "    exponent <- exponent %/% 2\n"
        "    if (exponent > 0) base <- md_mul(base, base)\n"
        "  }\n"
        "  result\n"
        "}\n",
        NULL};

static const char *const R_ABS[] = {
        "md_abs <- function(value) if (inherits(value, \"md_big\")) md_big_raw(1, value$d) else abs(value)\n",
        NULL};

static const char *const R_MIN[] = {
        "md_min <- function(a, b) if (isTRUE(b < a)) b else a\n",
        NULL};

static const char *const R_MAX[] = {
        "md_max <- function(a, b) if (isTRUE(b > a)) b else a\n",
        NULL};

static const char *const R_ROUND_INT[] = {
        "# round(): R rounds ties to the even neighbour, as Python does.\n"
        "md_round_int <- function(value) {\n"
        "  rounded <- round(value)\n"
        "  if (!isTRUE(rounded >= -2^63 && rounded < 2^63)) md_failure(\"cannot convert float to int\")\n"
        "  if (abs(rounded) < 9007199254740992) rounded + 0 else md_as_big(rounded)\n"
        "}\n",
        NULL};

static const char *const R_ROUND_TO[] = {
        "# sprintf rounds the exact binary value, ties to even, as Python does; md_dec_parse reads it back exactly.\n"
        "md_round_to <- function(value, digits) {\n"
        "  if (digits < 0 || digits > 100) md_failure(\"round precision must be between 0 and 100\")\n"
        "  if (!is.finite(value)) return(value)\n"
        "  md_dec_parse(sprintf(paste0(\"%.\", digits, \"f\"), value))\n"
        "}\n",
        NULL};

static const char *const R_RANGE_STEP[] = {
        "md_range_step <- function(step) {\n"
        "  if (step == 0) md_failure(\"range() step must not be zero\")\n"
        "  step\n"
        "}\n",
        NULL};

static const char *const R_UTF8[] = {
        "# Text is UTF-8: make sure the session can print it.\n"
        "if (!isTRUE(l10n_info()[[\"UTF-8\"]])) {\n"
        "  for (md_locale in c(\"C.UTF-8\", \"en_US.UTF-8\", \"UTF-8\")) {\n"
        "    if (nzchar(suppressWarnings(Sys.setlocale(\"LC_CTYPE\", md_locale)))) break\n"
        "  }\n"
        "}\n",
        NULL};

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static void put_all(Emitter *out, const char *const *chunks) {
    for (; *chunks; ++chunks) put(out, *chunks);
    put(out, "\n");
}

static void variable(Emitter *out, size_t index) {
    numbered_name(out, "md_var_", index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void arguments(Emitter *out, size_t first) {
    for (size_t a = first; a != SIZE_MAX; a = out->program->arguments[a].next) {
        if (a != first) put(out, ", ");
        value(out, out->program->arguments[a].expression);
    }
}

static void call1(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
}

static void call2(Emitter *out, const char *name, size_t left, size_t right) {
    put(out, name); put(out, "("); value(out, left); put(out, ", "); value(out, right); put(out, ")");
}

/* R reads a double literal exactly only when it is a short integer times a small power of ten: anything
 * longer is written in hexadecimal, which R reads exactly (subnormals scaled, since R reads those badly). */
static void float_value(Emitter *out, double value) {
    char text[40];
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(text, sizeof(text), "%.*g", precision, value);
        if (strtod(text, NULL) == value) break;
    }
    int digits = 0, fraction = 0, exponent = 0;
    bool in_fraction = false, leading = true;
    for (const char *p = text; *p; ++p) {
        if (*p == '.') in_fraction = true;
        else if (*p == 'e') {
            exponent = atoi(p + 1);
            break;
        } else if (*p >= '0' && *p <= '9') {
            if (in_fraction) ++fraction;
            if (*p != '0') leading = false;
            if (!leading) ++digits;
        }
    }
    int shift = exponent - fraction;
    if (value == 0 || (digits <= 15 && shift >= -22 && shift <= 22)) {
        put(out, text);
        if (!strpbrk(text, ".e")) put(out, ".0");
    } else if ((value < 0 ? -value : value) < DBL_MIN) {
        putf(out, "(%s * 0x1p-100)", md_hex_float(value * 0x1p100).text);
    } else {
        putf(out, "%s", md_hex_float(value).text);
    }
}

/* A string literal: \U{...} names any code point, so the file itself stays ASCII. */
static void string(Emitter *out, const char *text) {
    put(out, "\"");
    for (const unsigned char *p = (const unsigned char *)text; *p;) {
        if (*p >= 0x80) {
            putf(out, "\\U{%" PRIX32 "}", utf8_next(&p));
            continue;
        }
        unsigned char c = *p++;
        switch (c) {
        case '\\': put(out, "\\\\"); break;
        case '"': put(out, "\\\""); break;
        case '\n': put(out, "\\n"); break;
        case '\r': put(out, "\\r"); break;
        case '\t': put(out, "\\t"); break;
        default:
            if (c < 32 || c == 127) putf(out, "\\x%02x", (unsigned)c);
            else {
                char byte[2] = {(char)c, '\0'};
                put(out, byte);
            }
        }
    }
    put(out, "\"");
}

static const char *comparison_token(MdExprKind kind) {
    switch (kind) {
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " != ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    default: return NULL;
    }
}

static const char *helper_name(const MdExpr *expr) {
    bool integer = expr->type == MD_INT;
    switch (expr->kind) {
    case MD_ADD: return integer ? "md_add" : NULL;
    case MD_SUBTRACT: return integer ? "md_sub" : NULL;
    case MD_MULTIPLY: return integer ? "md_mul" : NULL;
    case MD_FLOOR_DIVIDE: return integer ? "md_floor_divide" : "md_float_floor";
    case MD_MODULO: return integer ? "md_modulo" : "md_float_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_POWER: return "md_power";
    case MD_REPEAT: return "md_repeat";
    case MD_CONCAT: return "paste0";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static bool small_int(const MdExpr *expr) {
    return expr->kind == MD_INTEGER && expr->value.integer > -9007199254740992LL &&
        expr->value.integer < 9007199254740992LL;
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (!small_int(expr)) putf(out, "md_big(\"%" PRId64 "\")", expr->value.integer);
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_value(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "TRUE" : "FALSE"); break;
    case MD_STRING: string(out, expr->value.text); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND:
        /* Braces evaluate the binding once, then the comparison that reads it. */
        put(out, "{"); variable(out, expr->value.binding.variable); put(out, " <- ");
        value(out, expr->value.binding.initializer); put(out, "; ");
        value(out, expr->value.binding.body); put(out, "}");
        break;
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "("); arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            out->bare = !paren;
            expression(out, expr->value.operands.left);
        } else call1(out, from == MD_INT ? "md_int_text" : from == MD_BOOL ? "md_bool_text" : "md_float_text",
                     expr->value.operands.left);
        break;
    }
    case MD_FAILURE:
        put(out, "md_failure(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        value(out, expr->value.operands.left);
        put(out, ", ");
        value(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: call1(out, "md_length", expr->value.operands.left); break;
    case MD_TO_FLOAT: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        if (small_int(operand)) float_value(out, (double)operand->value.integer);
        else call1(out, "md_float", expr->value.operands.left);
        break;
    }
    case MD_ABS: call1(out, expr->type == MD_INT ? "md_abs" : "abs", expr->value.operands.left); break;
    case MD_ROUND_INT: call1(out, "md_round_int", expr->value.operands.left); break;
    case MD_NOT:
        /* R's `!` binds more loosely than comparisons, so it always gets parentheses inside an operator. */
        put(out, paren ? "(!" : "!"); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    case MD_NEGATE: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        if (expr->type == MD_INT && !small_int(operand)) {
            call1(out, "md_neg", expr->value.operands.left);
            break;
        }
        /* R's bytecode compiler can merge the constants 0.0 and -0.0. */
        if (expr->type == MD_FLOAT && operand->kind == MD_FLOAT_LITERAL && operand->value.floating == 0.0) {
            put(out, "as.double(\"-0.0\")");
            break;
        }
        put(out, paren ? "(-" : "-"); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    }
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        const char *helper = helper_name(expr);
        if (helper) {
            call2(out, helper, left, right);
            break;
        }
        const char *op = expr->kind == MD_AND ? " && " : expr->kind == MD_OR ? " || " :
            expr->kind == MD_ADD ? " + " : expr->kind == MD_SUBTRACT ? " - " : expr->kind == MD_MULTIPLY ? " * " :
            comparison_token(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        if (comparison_token(expr->kind) && program->expressions[left].type == MD_FLOAT) {
            /* A comparison with NaN is NA in R, which `if` rejects; Python says False (True for !=). */
            put(out, expr->kind == MD_NOT_EQUAL ? "!isTRUE(" : "isTRUE(");
            value(out, left); put(out, expr->kind == MD_NOT_EQUAL ? " == " : op); value(out, right);
            put(out, ")");
            break;
        }
        if (paren) put(out, "(");
        out->bare = same_chain(program, expr, left);
        expression(out, left); put(out, op); expression(out, right);
        if (paren) put(out, ")");
        break;
    }
    }
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth) {
    put(out, "if ("); value(out, statement->value.branch.condition); put(out, ") {\n");
    block(out, statement->value.branch.body, depth + 1);
    indent_by(out, depth, "  ");
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        put(out, "} else ");
        if_chain(out, next, depth);
        return;
    }
    if (!empty_block(alternate)) {
        put(out, "} else {\n");
        block(out, alternate, depth + 1);
        indent_by(out, depth, "  ");
    }
    put(out, "}\n");
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) value(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void step_value(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.known_step) value(out, statement->value.range.step);
    else putf(out, "md_step_%zu", index);
}

/* A while loop: ints never overflow in R, so the counter just steps. When the body continues or assigns the
 * loop variable, a separate cursor advances first, so `next` cannot skip the step. */
static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    const MdProgram *program = out->program;
    RangeShape shape = range_shape(program, statement);
    bool cursor = shape.own_cursor || loop_continues(program, statement->value.range.body);
    size_t target = statement->value.range.variable;
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
    put(out, " <- "); value(out, statement->value.range.start); put(out, "\n");
    if (!shape.literal_stop) {
        indent_by(out, depth, "  ");
        putf(out, "md_stop_%zu <- ", index); value(out, statement->value.range.stop); put(out, "\n");
    }
    if (!shape.known_step) {
        indent_by(out, depth, "  ");
        putf(out, "md_step_%zu <- md_range_step(", index); value(out, statement->value.range.step); put(out, ")\n");
    }
    indent_by(out, depth, "  ");
    put(out, "while (");
    if (shape.known_step) {
        if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
        put(out, shape.ascending ? " < " : " > "); limit(out, statement, shape, index);
    } else {
        for (int pass = 0; pass < 2; ++pass) {
            putf(out, pass ? " || (md_step_%zu < 0 && " : "(md_step_%zu > 0 && ", index);
            if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
            put(out, pass ? " > " : " < "); limit(out, statement, shape, index); put(out, ")");
        }
    }
    put(out, ") {\n");
    if (cursor) {
        indent_by(out, depth + 1, "  ");
        variable(out, target); putf(out, " <- md_cursor_%zu\n", index);
        indent_by(out, depth + 1, "  ");
        putf(out, "md_cursor_%zu <- md_add(md_cursor_%zu, ", index, index);
        step_value(out, statement, shape, index); put(out, ")\n");
    }
    block(out, statement->value.range.body, depth + 1);
    if (!cursor && !block_ends(program, statement->value.range.body)) {
        indent_by(out, depth + 1, "  ");
        variable(out, target); put(out, " <- md_add("); variable(out, target); put(out, ", ");
        step_value(out, statement, shape, index); put(out, ")\n");
    }
    indent_by(out, depth, "  "); put(out, "}\n");
}

static void print_argument(Emitter *out, size_t index) {
    MdType type = out->program->expressions[index].type;
    if (type == MD_TEXT) value(out, index);
    else call1(out, type == MD_INT ? "md_int_text" : type == MD_BOOL ? "md_bool_text" : "md_float_text", index);
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "  ");
        switch (statement->kind) {
        case MD_DECLARE: case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " <- ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "md_print(");
            for (size_t a = statement->value.first_argument; a != SIZE_MAX; a = program->arguments[a].next) {
                if (a != statement->value.first_argument) put(out, ", ");
                print_argument(out, program->arguments[a].expression);
            }
            put(out, ")\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth);
            break;
        case MD_WHILE:
            put(out, "while ("); value(out, statement->value.branch.condition); put(out, ") {\n");
            block(out, statement->value.branch.body, depth + 1);
            indent_by(out, depth, "  "); put(out, "}\n");
            break;
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return("); value(out, statement->value.expression); put(out, ")\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "next\n"); break;
        case MD_PASS: put(out, "# no operation\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static bool non_ascii(const MdProgram *program) {
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        if (expr->kind != MD_STRING) continue;
        for (const unsigned char *p = (const unsigned char *)expr->value.text; *p; ++p) {
            if (*p >= 0x80) return true;
        }
    }
    return false;
}

static void runtime(Emitter *out, const MdProgram *program, const Usage *use) {
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "md_utf8_char <- function(code) {\n"
                 "  if (!is.numeric(code) || code <= 0 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return(\"\")\n"
                 "  intToUtf8(as.integer(code))\n"
                 "}\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "md_utf8_byte <- function(text, offset) {\n"
                 "  bytes <- charToRaw(enc2utf8(text))\n"
                 "  if (!is.numeric(offset) || offset < 0 || offset >= length(bytes)) return(-1)\n"
                 "  as.integer(bytes[offset + 1])\n"
                 "}\n"
                 "\n");
    }
    bool integers = false;
    for (size_t i = 0; i < program->expression_count; ++i) integers |= program->expressions[i].type == MD_INT;
    bool decimal = use->float_text || use->any[MD_ROUND_TO];
    bool exact_float = decimal || use->any[MD_TO_FLOAT];
    if (non_ascii(program)) put_all(out, R_UTF8);
    if (use->print) put_all(out, R_PRINT);
    if (use->print || use->text_of[MD_BOOL]) put_all(out, R_BOOL_TEXT);
    put_all(out, R_FAILURE);
    if (integers || exact_float) put_all(out, R_BIG_CORE);
    if (exact_float) put_all(out, R_EXACT_FLOAT);
    if (decimal) put_all(out, R_DECIMAL);
    if (use->any[MD_LENGTH]) put_all(out, R_LENGTH);
    if (use->any[MD_REPEAT]) put_all(out, R_REPEAT);
    if (use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO]) put_all(out, R_SMALL);
    if (use->on_int[MD_FLOOR_DIVIDE]) put_all(out, R_FLOOR_DIVIDE);
    if (use->on_int[MD_MODULO]) put_all(out, R_MODULO);
    if (use->any[MD_DIVIDE]) put_all(out, R_FLOAT_DIVIDE);
    if (use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO]) put_all(out, R_FMOD);
    if (use->on_float[MD_FLOOR_DIVIDE]) put_all(out, R_FLOAT_FLOOR);
    if (use->on_float[MD_MODULO]) put_all(out, R_FLOAT_MODULO);
    if (use->any[MD_POWER]) put_all(out, R_POWER);
    if (use->on_int[MD_ABS]) put_all(out, R_ABS);
    if (use->any[MD_MIN]) put_all(out, R_MIN);
    if (use->any[MD_MAX]) put_all(out, R_MAX);
    if (use->any[MD_ROUND_INT]) put_all(out, R_ROUND_INT);
    if (use->any[MD_ROUND_TO]) put_all(out, R_ROUND_TO);
    if (use->range) put_all(out, R_RANGE_STEP);
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "# Generated by Markdown Code. Run with: Rscript <file>.R (base R only)\n\n");
    runtime(&out, program, &use);
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        function_name(&out, function); put(&out, " <- function(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            if (j) put(&out, ", ");
            variable(&out, function->first_parameter + j);
        }
        put(&out, ") {\n");
        /* R promises would otherwise defer or skip supplied arguments. */
        for (size_t j = 0; j < function->parameter_count; ++j) {
            put(&out, "  force("); variable(&out, function->first_parameter + j); put(&out, ")\n");
        }
        block(&out, function->body, 1);
        put(&out, "}\n\n");
    }
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        variable(&out, statement->value.assignment.variable); put(&out, " <- ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n");
    put(&out, "md_main <- function() {\n");
    block(&out, program->main, 1);
    put(&out, "}\n\nmd_main()\n");
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "r", ".R", emit, true, false};
    return &generator;
}
