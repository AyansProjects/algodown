// Source: sensor_core.md
package algodown_sensor_core_test

import (
	"encoding/csv"
	"fmt"
	"math"
	"os"
	"strconv"
	"testing"

	sensor "algodown-sensor-core"
)

var coefficients = []float64{-0.35, 1.02, 0.0004}

func TestVectors(t *testing.T) {
	f, err := os.Open("test_vectors.csv")
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	rows, err := csv.NewReader(f).ReadAll()
	if err != nil || len(rows) != 1001 {
		t.Fatalf("CSV rows %d, error %v", len(rows), err)
	}
	rows = rows[1:]
	number := func(field string) float64 {
		n, err := strconv.ParseFloat(field, 64)
		if err != nil {
			t.Fatal(err)
		}
		return n
	}
	raw := make([]float64, len(rows))
	for i, row := range rows {
		raw[i] = number(row[0])
	}
	result, err := sensor.Score(raw, coefficients)
	if err != nil {
		t.Fatal(err)
	}
	values, scores, alerts := result.V0(), result.V1(), result.V2()
	if len(values) != len(rows) || len(scores) != len(rows) || len(alerts) != len(rows) {
		t.Fatal("wrong output length")
	}
	for i, row := range rows {
		if !(math.Abs(values[i]-number(row[1])) <= 1e-9 && math.Abs(scores[i]-number(row[2])) <= 1e-9) ||
			strconv.FormatBool(alerts[i]) != row[3] {
			t.Fatalf("mismatch at sample %d", i)
		}
	}
	fmt.Println("E4 vectors", len(rows))
}

func TestValidation(t *testing.T) {
	rejects := func(raw, coeffs []float64, message string) {
		t.Helper()
		if _, err := sensor.Score(raw, coeffs); err == nil || err.Error() != message {
			t.Fatalf("expected %s, got %v", message, err)
		}
	}
	rejects(nil, coefficients, "EmptyInput")
	fmt.Println("E4 passed EmptyInput")
	for _, bad := range []float64{math.NaN(), math.Inf(1), math.Inf(-1)} {
		rejects([]float64{25, bad}, coefficients, "NonFiniteInput")
		rejects([]float64{25}, []float64{1, bad, 0}, "NonFiniteInput")
	}
	fmt.Println("E4 passed NonFiniteInput")
	for _, n := range []int{0, 2, 4} {
		rejects([]float64{25}, make([]float64, n), "InvalidCoefficients")
	}
	fmt.Println("E4 passed InvalidCoefficients")
}

func TestBoundary(t *testing.T) {
	raw := []float64{40}
	for i := 0; i < 11; i++ {
		raw = append(raw, 41)
	}
	for i := 0; i < 100; i++ {
		raw = append(raw, 25)
	}
	result, err := sensor.Score(raw, []float64{0, 1, 0})
	if err != nil || result.V1()[0] != 0.75 || result.V2()[111] {
		t.Fatal("threshold or reset")
	}
	for i, alert := range result.V2()[:12] {
		if alert != (i >= 10) {
			t.Fatalf("streak at index %d", i)
		}
	}
	fmt.Println("E4 passed boundary")
}
