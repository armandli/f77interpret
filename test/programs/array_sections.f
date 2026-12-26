C     Array sections (ADR-061) in expressions and as targets of
C     assignments.
      PROGRAM ARRSEC
      INTEGER A(9), B(0:5), M(3,4), T(2,3,4), I, J, K, F, CALLS
      INTEGER*8 I8
      INTEGER*1 I1
      REAL X(8), Y(8), E(4)
      REAL*8 D(3,3)
      COMPLEX Z(4)
      LOGICAL L(6)
      CHARACTER*5 C(4), W*8, CM(2,2)*3
      COMMON /CNT/ CALLS
      EXTERNAL F
      EQUIVALENCE (X(3), E(1))
      DATA A /1, 2, 3, 4, 5, 6, 7, 8, 9/, B /10, 11, 12, 13, 14, 15/
      DATA C /'abcde', 'fghij', 'klmno', 'pqrst'/, W /'12345678'/
      DATA X /1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0/
      DATA Z /(1.0,2.0), (3.0,4.0), (5.0,6.0), (7.0,8.0)/
      DO 10 J = 1, 4
        DO 10 I = 1, 3
          M(I,J) = 10 * I + J
   10 CONTINUE
      DO 20 K = 1, 4
        DO 20 J = 1, 3
          DO 20 I = 1, 2
            T(I,J,K) = 100 * I + 10 * J + K
   20 CONTINUE
      DO 30 J = 1, 3
        DO 30 I = 1, 3
          D(I,J) = I - J * 0.5D0
   30 CONTINUE
      CALLS = 0
      K = 2
      I1 = 3
      I8 = 9223372036854775807_8
C     every form of a triplet
      PRINT *, A(:), A(3:), A(:3), A(2:4)
      PRINT *, A(::4), A(2::3), A(:7:3), A(9:1:-4), A(::-1), A(4:3)
      PRINT *, B(:), B(4:1:-2), B(K:K+1), A(I1:I1*2:I1), A(1:9:I8)
      PRINT *, A(20:K), A(0:1:-1), SIZE(A(20:10))
      PRINT *, M(2,:), M(:,3), M(2:1:-1,:), M(:,4:1:-3), M(3:3,2)
      PRINT *, T(:,K,::2), T(1,:,3), T(2,3:1:-1,K:), T(:,1:1,4)
      PRINT *, Z(4:1:-2), D(3:1:-2,2:)
C     expressions and functions
      PRINT *, A(1:3) + A(7:9) * 2, -M(1,:), M(1:2,2) - B(1:0:-1)
      PRINT *, SUM(A(::2)), MAXVAL(M(:,2:3), DIM=1), MAXLOC(A(9:2:-1))
      PRINT *, MATMUL(M(1:2,1:3), T(1,:,1:2)), TRANSPOSE(M(1:3:2,2:4))
      PRINT *, DOT_PRODUCT(M(1,:), A(4:1:-1)), CSHIFT(A(2:8:2), 1)
      PRINT *, PACK(M(:,1:2), M(:,3:4) .GT. 15), SQRT(X(:3))
      PRINT *, SPREAD(A(2:3), 1, 2)
      PRINT *, RESHAPE(A(9:4:-1), SHAPE(M(1:2,2:4)))
      PRINT *, MERGE(A(1:3), A(4:6), M(:,1) .EQ. 21), SUM(D(2,:))
      IF (ANY(A(1:4) .EQ. M(1,1:4) - 9)) PRINT *, 'any'
      PRINT *, SIZE(M(:,::2)), SHAPE(T(:,2,1:3)), LBOUND(B(2:4)),
     &  UBOUND(B(2:4), 1), SIZEOF(D(:,1)), RANK(T(1,:,:)), KIND(D(:,1))
      PRINT *, IS_CONTIGUOUS(M(:,2:3)), IS_CONTIGUOUS(M(2,:)),
     &  IS_CONTIGUOUS(M(1:2,3)), LOC(A(3:)) - LOC(A)
C     CHARACTER
      PRINT *, C(2:3), C(4:1:-3), C(:)(2:3), C(1:2)(K:), C(::2)(:1)
      PRINT *, W(2:3), C(2)(1:1), LEN(C(1:2)), LEN(C(1:2)(2:4)), W(5:)
      PRINT *, C(1:2) // C(3:4)(1:1), C(1:3) .LT. C(2:4)
      PRINT *, ICHAR(C(:)(3:3))
      PRINT *, MAXVAL(C(1:3)), INDEX(C(1:2), 'g')
      C(1:2)(1:1) = 'Z'
      C(3:4) = C(4:3:-1)
      PRINT *, C
      C(:)(2:4) = C(:)(1:3)
      PRINT *, C
      CM(1,:) = C(1:3:2)
      CM(2,:)(2:) = 'x'
      CM(2,:)(1:1) = CM(1,2:1:-1)(3:3)
      PRINT *, CM
C     targets
      A(2:4) = 0
      PRINT *, A
      A(::3) = A(9:7:-1) * 10
      PRINT *, A
      M(2,:) = M(1,4:1:-1)
      M(:,1) = M(1:3,4) + 1
      PRINT *, M
      T(:,2:3,1:4:3) = T(2:1:-1,1:2,3:4)
      PRINT *, T
C     the right side is complete before anything is stored
      A = B(0)
      DO 40 I = 1, 9
        A(I) = I
   40 CONTINUE
      A(2:9) = A(1:8)
      PRINT *, A
      A(1:8) = A(2:9)
      PRINT *, A
      A(9:1:-1) = A
      PRINT *, A
      A(1:9:2) = A(5:1:-1)
      PRINT *, A
      A(2:8) = A(1:7) + A(3:9)
      PRINT *, A
      A(3:5) = A(4)
      PRINT *, A
      M(1:3,1:3) = TRANSPOSE(M(1:3,2:4))
      PRINT *, M
      M(:,2:4) = M(:,1:3)
      PRINT *, M
      X(1:4) = E(4:1:-1)
      PRINT *, X
      X(5:8) = E * 2
      PRINT *, X
      Y(1:7:2) = X(2:8:2)
      Y(8:2:-2) = X(1:7:2)
      PRINT *, Y
      L = .FALSE.
      L(2:5:3) = .TRUE.
      L(1:3) = .NOT. L(3:5)
      PRINT *, L
C     subscripts are evaluated once
      A(F(1):F(3)) = F(5)
      PRINT *, A, CALLS
      A(F(2):F(8):F(3)) = A(F(1):F(3)) * 2
      PRINT *, A, CALLS
      END
C     its argument, counting the calls
      INTEGER FUNCTION F(I)
      INTEGER I, CALLS
      COMMON /CNT/ CALLS
      CALLS = CALLS + 1
      F = I
      END
