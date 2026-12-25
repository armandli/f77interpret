C     RANDOM_NUMBER after RANDOM_SEED(PUT=...) gives libgfortran's values
      PROGRAM RANDOM
      INTEGER K(8), L(10)
      REAL X, A(5), B(2, 3)
      DOUBLE PRECISION D, E(4)
      CALL RANDOM_SEED(SIZE=N)
      PRINT *, N
      DO 10 I = 1, 8
   10 K(I) = I * 1234567
      CALL RANDOM_SEED(PUT=K)
      CALL RANDOM_NUMBER(X)
      CALL RANDOM_NUMBER(D)
      PRINT '(Z9.8, Z17.16)', X, D
      CALL RANDOM_NUMBER(A)
      CALL RANDOM_NUMBER(E)
      CALL RANDOM_NUMBER(B)
      CALL RANDOM_NUMBER(A(2))
      PRINT '(5Z9.8)', A
      PRINT '(4Z17.16)', E
      PRINT '(3Z9.8)', B
      L(9) = 9
      CALL RANDOM_SEED(GET=L)
      PRINT '(3I12)', (L(I), I = 1, 9)
C     the same values again
      CALL RANDOM_NUMBER(X)
      CALL RANDOM_SEED(PUT=L)
      CALL RANDOM_NUMBER(Y)
      PRINT *, X .EQ. Y
C     the state without a bit
      DO 20 I = 1, 8
   20 K(I) = 0
      CALL RANDOM_SEED(PUT=K)
      CALL RANDOM_NUMBER(D)
      PRINT '(Z17.16)', D
      CALL RANDOM_INIT(.TRUE., .TRUE.)
      CALL RANDOM_NUMBER(X)
      PRINT *, X
      CALL RANDOM_INIT(IMAGE_DISTINCT=.FALSE., REPEATABLE=.TRUE.)
      CALL RANDOM_NUMBER(Y)
      PRINT *, X .EQ. Y
C     other places, not known
      CALL RANDOM_SEED()
      CALL RANDOM_SEED(GET=K)
      CALL RANDOM_SEED
      CALL RANDOM_SEED(GET=L)
      I = 0
      DO 30 J = 1, 8
   30 IF (K(J) .NE. L(J)) I = 1
      PRINT *, I
      S = 0.0
      DO 40 I = 1, 10000
      CALL RANDOM_NUMBER(X)
      IF (X .LT. 0.0 .OR. X .GE. 1.0) PRINT *, 'BAD', X
   40 S = S + X
      PRINT *, ABS(S / 10000 - 0.5) .LT. 0.05
      END
