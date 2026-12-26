C     Assignments to whole arrays (ADR-059): the value is as if computed
C     before the first element changes.
      PROGRAM ARRASG
      INTEGER I, IA(4), IB(4), M(2,3), K, IZ(0)
      INTEGER*1 I1(4)
      INTEGER*8 I8(4)
      REAL A(4), R(6), S(4), T(4), F
      REAL*8 D(4), DD(3)
      COMPLEX Z(4)
      LOGICAL L(4), L1(4)
      CHARACTER*4 C(3), CC(3)
      CHARACTER*2 E(3)
      CHARACTER*12 G
      EQUIVALENCE (R(1), S(1)), (R(2), T(1)), (R(1), DD(1))
      EQUIVALENCE (G, C(1))
      COMMON /CNT/ K
      K = 0
      IA = 7
      IB = IA
      IB(2) = -3
      IA = IB*2
      PRINT *, IA, IB
      A = IB
      D = A/3
      I1 = IA*10
      I8 = 2.9D0
      Z = A
      PRINT *, A, D, I1, I8, Z
      M = 0
      M(2,3) = 5
      M = M + 1
      PRINT *, M
      IA = Z*1.5
      PRINT *, IA
C     the element is taken before the array changes
      DO 1 I = 1, 4
    1 A(I) = 2*I
      A = A/A(1)
      PRINT *, A
      A = A/A(3)
      PRINT *, A
      A = A(4)
      PRINT *, A
      IA = IA(1) + IB(2)
      PRINT *, IA
C     arrays that overlap
      DO 2 I = 1, 6
    2 R(I) = I
      T = S + 1
      PRINT *, R
      S = T*2
      PRINT *, R
      T = S
      PRINT *, R
      S = T
      PRINT *, R
      S = DD(1)
      PRINT *, S
      DD = 1.5D0
      DD = DD + S(1)
      PRINT *, DD
C     CHARACTER: blanks or cut, and overlapping parts
      C = 'ab'
      C(2) = 'cdef'
      CC = C
      PRINT *, C, G
      E = C
      C = E
      PRINT *, E, C
      C = CC // 'z'
      E = C // 'q'
      PRINT *, C, E
      C = C(2)
      PRINT *, C
      C = '12' // C(1) // CC(2)
      PRINT *, C
      L = IB .GT. 0
      L1 = .NOT. L
      PRINT *, L, L1
C     once, also for an array without elements
      A = A*0 + F(2.0)
      A = F(1.0)
      IZ = F(1.0)
      IZ = IZ + INT(F(1.0))
      PRINT *, K, A, IZ
      CALL LOWER(A, IA, R, 4, 2)
      PRINT *, A, IA, R
      CALL PLACES
      CALL ENDS
      END

C     operands in the storage of the array: at the same place, elements
C     of another size, before it and after it; CHARACTER scalars in it
      SUBROUTINE PLACES
      INTEGER I, J(6), J1(4), J2(4)
      INTEGER*2 I2(4)
      REAL A(4), Q(4)
      REAL*8 D(4)
      COMPLEX Z(4)
      LOGICAL L(3)
      CHARACTER*2 C(3), D2(3), B(4)
      CHARACTER*2 F1(3), F2(3)
      EQUIVALENCE (Z, Q), (D, I2), (J(1), J1(1)), (J(3), J2(1))
      EQUIVALENCE (F1(1), B(1)), (F2(1), B(2))
      DATA A /1.0, 2.0, 3.0, 4.0/, L /2*.FALSE., .TRUE./
      DATA C /'b', 'a', 'c'/, D2 /'d1', 'd2', 'd3'/
      Q = A
      Z = Q
      PRINT *, Z
      Q = Z
      PRINT *, Q
      I2 = A
      D = I2
      PRINT *, D
      I2 = D + 1
      PRINT *, I2
      DO 1 I = 1, 6
    1 J(I) = I
      J2 = -J1
      PRINT *, J
      J1 = J2 + J1
      PRINT *, J
      J2 = J1
      PRINT *, J
      J1 = J2
      PRINT *, J
      C = MERGE(C(2), D2, L)
      PRINT *, C
      C = C(3) // 'x'
      PRINT *, C
      C = D2(2)(2:2) // C
      PRINT *, C
      B(1) = 'p'
      B(2) = 'q'
      B(3) = 'r'
      B(4) = 's'
      F2 = '1' // F1
      PRINT *, B
      F1 = MAX(F2, F1)
      PRINT *, B
      END

      SUBROUTINE LOWER(A, IA, R, N, K)
      INTEGER N, K, IA(-1:N-2)
      REAL A(0:N-1), R(K, K+1), B(4), C(2, 3)
      DO 1 I = 1, 4
    1 B(I) = I
      A = B
      IA = A(1) + B
      C = 1
      R = C*N
      C(2,3) = 9
      R = R - C
      A = A - IA
      END

C     an operand that must be copied before one that need not, and operands
C     that end where the array begins or begin where it ends
      SUBROUTINE ENDS
      INTEGER I, J(8), J1(4), J2(4), J3(4), N(12), LOW(4), MID(4)
      INTEGER*2 HIGH(4), LAST(4)
      EQUIVALENCE (J(1), J1(1)), (J(2), J2(1))
      EQUIVALENCE (N(1), LOW(1)), (N(3), LAST(1)), (N(5), MID(1))
      EQUIVALENCE (N(9), HIGH(1))
      DATA J3 /100, 200, 300, 400/
      DO 1 I = 1, 8
    1 J(I) = I
      LOW = 5
      LAST = 7
      HIGH = 3
      MID = LOW + HIGH
      PRINT *, MID, LAST, HIGH
      MID = LAST*HIGH + LOW
      PRINT *, MID, LAST, HIGH
      J2 = J1 + J3
      PRINT *, J
      J2 = J1*2 + J2
      PRINT *, J
      J2 = J1 + J2 + J3
      PRINT *, J
      END

      REAL FUNCTION F(X)
      REAL X
      COMMON /CNT/ K
      K = K + 1
      F = X + K
      END
