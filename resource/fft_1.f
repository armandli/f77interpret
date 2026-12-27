C     FOURIER TRANSFORM: COMPLEX arrays, bit reversal, nested loops
C     with a step that changes, and EQUIVALENCE of COMPLEX and REAL
      PROGRAM FFT
      INTEGER N, I
      REAL PI
      PARAMETER (N = 16, PI = 3.14159265)
      COMPLEX X(N), Y(N)
      REAL PARTS(2, N), WORST
      EQUIVALENCE (X, PARTS)
C     two waves, with 2 and 5 periods
      DO 10 I = 1, N
10      X(I) = CMPLX(COS(2 * PI * 2 * (I - 1) / N) +
     &               0.5 * SIN(2 * PI * 5 * (I - 1) / N), 0.0)
      DO 20 I = 1, N
20      Y(I) = X(I)
      CALL TRANSF(X, N, -1)
      DO 40 I = 1, N / 2 + 1
        IF (CABS(X(I)) .GT. 1E-3)
     &    PRINT 30, I - 1, CABS(X(I)) * 2 / N, NINT(PARTS(1, I)),
     &              NINT(PARTS(2, I))
30      FORMAT (1X, 'FREQUENCY', I3, ' AMPLITUDE', F6.3, ' PARTS', 2I4)
40    CONTINUE
      CALL TRANSF(X, N, 1)
      WORST = 0.0
      DO 50 I = 1, N
50      WORST = AMAX1(WORST, CABS(X(I) / N - Y(I)))
      PRINT *, 'THE INVERSE GIVES THE SIGNAL BACK', WORST .LT. 1E-5
      END
      SUBROUTINE TRANSF(X, N, SIGN)
      INTEGER N, SIGN, I, J, M, HALF
      COMPLEX X(N), T, W, STEP
      REAL PI
      PARAMETER (PI = 3.14159265)
      J = 1
      DO 20 I = 1, N
        IF (I .LT. J) THEN
          T = X(J)
          X(J) = X(I)
          X(I) = T
        END IF
        M = N / 2
10      IF (M .GE. 1 .AND. J .GT. M) THEN
          J = J - M
          M = M / 2
          GO TO 10
        END IF
20      J = J + M
      HALF = 1
30    IF (HALF .GE. N) RETURN
      STEP = CEXP(CMPLX(0.0, SIGN * PI / HALF))
      W = (1.0, 0.0)
      DO 50 M = 1, HALF
        DO 40 I = M, N, 2 * HALF
          T = W * X(I + HALF)
          X(I + HALF) = X(I) - T
40        X(I) = X(I) + T
50      W = W * STEP
      HALF = 2 * HALF
      GO TO 30
      END
