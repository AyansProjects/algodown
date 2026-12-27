// Source: sensor_core.md
use algodown_sensor_core::Score;

const COEFFICIENTS: &[f64] = &[-0.35, 1.02, 0.0004];

#[test]
fn vectors() {
    let rows: Vec<_> = include_str!("../test_vectors.csv")
        .lines()
        .skip(1)
        .map(|line| line.split(',').collect::<Vec<_>>())
        .collect();
    assert_eq!(rows.len(), 1000);
    let raw: Vec<f64> = rows.iter().map(|r| r[0].parse().unwrap()).collect();
    let result = Score(&raw, COEFFICIENTS).unwrap();
    assert_eq!([result.v0.len(), result.v1.len(), result.v2.len()], [1000; 3]);
    for (i, row) in rows.iter().enumerate() {
        assert!((result.v0[i] - row[1].parse::<f64>().unwrap()).abs() <= 1e-9, "calibration {i}");
        assert!((result.v1[i] - row[2].parse::<f64>().unwrap()).abs() <= 1e-9, "EWMA {i}");
        assert_eq!(result.v2[i], row[3].parse::<bool>().unwrap(), "alert {i}");
    }
    println!("E4 vectors {}", rows.len());
}

#[test]
fn validation() {
    let rejects = |raw: &[f64], coeffs: &[f64], message: &str| {
        assert_eq!(Score(raw, coeffs).unwrap_err().message, message);
    };
    rejects(&[], COEFFICIENTS, "EmptyInput");
    println!("E4 passed EmptyInput");
    for bad in [f64::NAN, f64::INFINITY, f64::NEG_INFINITY] {
        rejects(&[25.0, bad], COEFFICIENTS, "NonFiniteInput");
        rejects(&[25.0], &[1.0, bad, 0.0], "NonFiniteInput");
    }
    println!("E4 passed NonFiniteInput");
    for n in [0, 2, 4] {
        rejects(&[25.0], &vec![1.0; n], "InvalidCoefficients");
    }
    println!("E4 passed InvalidCoefficients");
}

#[test]
fn boundary() {
    let mut raw = vec![40.0];
    raw.extend([41.0; 11]);
    raw.extend([25.0; 100]);
    let result = Score(&raw, &[0.0, 1.0, 0.0]).unwrap();
    assert_eq!(result.v1[0], 0.75);
    assert_eq!(&result.v2[..10], &[false; 10]);
    assert_eq!(&result.v2[10..12], &[true; 2]);
    assert!(!result.v2[111]);
    println!("E4 passed boundary");
}
