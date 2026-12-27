C     LINEAR EQUATIONS: LU decomposition with row exchanges. Matrices
C     with adjustable bounds, a singular one leaves by an alternate
C     return, the inverse is found column by column.
      PROGRAM MATRIX
      INTEGER MAX
      PARAMETER (MAX = 5)
      DOUBLE PRECISION A(MAX, MAX), LU(MAX, MAX), B(MAX), X(MAX)
      DOUBLE PRECISION INV(MAX, MAX), DET, ERROR
      INTEGER PIVOT(MAX), N, I, J, K
      DATA N /3/
      DATA ((A(I, J), J = 1, 3), I = 1, 3)
     &     /2D0, 1D0, -1D0, -3D0, -1D0, 2D0, -2D0, 1D0, 2D0/
      DATA (B(I), I = 1, 3) /8D0, -11D0, -3D0/
      CALL COPY(A, LU, MAX, N)
      CALL DECOMP(LU, MAX, N, PIVOT, DET, *100)
      PRINT 10, 'DETERMINANT', DET
      CALL SOLVE(LU, MAX, N, PIVOT, B, X)
      PRINT 10, 'SOLUTION', (X(I), I = 1, N)
10    FORMAT (1X, A12, 5F10.4)
      DO 30 J = 1, N
        DO 20 I = 1, N
20        B(I) = 0D0
        B(J) = 1D0
30      CALL SOLVE(LU, MAX, N, PIVOT, B, INV(1, J))
      DO 40 I = 1, N
40      PRINT 10, 'INVERSE', (INV(I, J), J = 1, N)
C     the largest element of A * INV - 1
      ERROR = 0D0
      DO 60 I = 1, N
        DO 60 J = 1, N
          DET = 0D0
          IF (I .EQ. J) DET = -1D0
          DO 50 K = 1, N
50          DET = DET + A(I, K) * INV(K, J)
60        ERROR = DMAX1(ERROR, DABS(DET))
      PRINT *, 'ERROR IS SMALL', ERROR .LT. 1D-12
C     the third row becomes the sum of the others
      DO 70 J = 1, N
70      LU(3, J) = A(1, J) + A(2, J)
      DO 80 I = 1, 2
        DO 80 J = 1, N
80        LU(I, J) = A(I, J)
      CALL DECOMP(LU, MAX, N, PIVOT, DET, *100)
      PRINT *, 'NOT REACHED'
      STOP
100   PRINT *, 'THE MATRIX IS SINGULAR'
      END
      SUBROUTINE COPY(A, B, LDA, N)
      INTEGER LDA, N, I, J
      DOUBLE PRECISION A(LDA, *), B(LDA, *)
      DO 10 J = 1, N
        DO 10 I = 1, N
10        B(I, J) = A(I, J)
      END
      SUBROUTINE DECOMP(A, LDA, N, PIVOT, DET, *)
      INTEGER LDA, N, PIVOT(N), I, J, K, P
      DOUBLE PRECISION A(LDA, N), DET, T
      DET = 1D0
      DO 50 K = 1, N
        P = K
        DO 10 I = K + 1, N
10        IF (ABS(A(I, K)) .GT. ABS(A(P, K))) P = I
        PIVOT(K) = P
        IF (ABS(A(P, K)) .LT. 1D-12) RETURN 1
        IF (P .NE. K) THEN
          DET = -DET
          DO 20 J = 1, N
            T = A(K, J)
            A(K, J) = A(P, J)
20          A(P, J) = T
        END IF
        DET = DET * A(K, K)
        DO 40 I = K + 1, N
          A(I, K) = A(I, K) / A(K, K)
          DO 30 J = K + 1, N
30          A(I, J) = A(I, J) - A(I, K) * A(K, J)
40      CONTINUE
50    CONTINUE
      END
      SUBROUTINE SOLVE(LU, LDA, N, PIVOT, B, X)
      INTEGER LDA, N, PIVOT(N), I, J
      DOUBLE PRECISION LU(LDA, N), B(N), X(N), T
      DO 10 I = 1, N
10      X(I) = B(I)
      DO 20 I = 1, N
        T = X(PIVOT(I))
        X(PIVOT(I)) = X(I)
20      X(I) = T
      DO 30 I = 2, N
        DO 30 J = 1, I - 1
30        X(I) = X(I) - LU(I, J) * X(J)
      DO 50 I = N, 1, -1
        DO 40 J = I + 1, N
40        X(I) = X(I) - LU(I, J) * X(J)
50      X(I) = X(I) / LU(I, I)
      END
