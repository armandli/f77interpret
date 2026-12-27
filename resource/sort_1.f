C     SORTING: quicksort without recursion, with a stack of its own.
C     The order is a function given as an argument, and only an index
C     is sorted, so the records stay where they are.
      PROGRAM SORTS
      INTEGER N
      PARAMETER (N = 8)
      CHARACTER*8 NAMES(N)
      INTEGER AGES(N), IDX(N), I
      COMMON /PEOPLE/ AGES, NAMES
      LOGICAL BYNAME, BYAGE
      EXTERNAL BYNAME, BYAGE
      DATA NAMES /'GRACE', 'JOHN', 'ADA', 'DENNIS', 'KEN', 'BARBARA',
     &            'EDSGER', 'ALAN'/
      DATA AGES /45, 30, 36, 41, 30, 52, 45, 41/
      CALL SORT(IDX, N, BYNAME)
      PRINT 10, 'NAME', (NAMES(IDX(I)), AGES(IDX(I)), I = 1, N)
      CALL SORT(IDX, N, BYAGE)
      PRINT 10, 'AGE', (NAMES(IDX(I)), AGES(IDX(I)), I = 1, N)
10    FORMAT (1X, 'BY ', A / (4(2X, A8, I3)))
      END
      LOGICAL FUNCTION BYNAME(I, J)
      LOGICAL BYAGE
      INTEGER I, J, AGES(8)
      CHARACTER*8 NAMES(8)
      COMMON /PEOPLE/ AGES, NAMES
      BYNAME = LLT(NAMES(I), NAMES(J))
      RETURN
C     the oldest first, the name decides between equal ages
      ENTRY BYAGE(I, J)
      IF (AGES(I) .NE. AGES(J)) THEN
        BYAGE = AGES(I) .GT. AGES(J)
      ELSE
        BYAGE = LLT(NAMES(I), NAMES(J))
      END IF
      END
      SUBROUTINE SORT(IDX, N, LESS)
      INTEGER N, IDX(N), DEPTH
      LOGICAL LESS
      EXTERNAL LESS
      PARAMETER (DEPTH = 32)
      INTEGER STACK(2, DEPTH), TOP, LOW, HIGH, I, J, PIVOT, T
      DO 10 I = 1, N
10      IDX(I) = I
      TOP = 1
      STACK(1, 1) = 1
      STACK(2, 1) = N
20    IF (TOP .EQ. 0) RETURN
      LOW = STACK(1, TOP)
      HIGH = STACK(2, TOP)
      TOP = TOP - 1
30    IF (LOW .GE. HIGH) GO TO 20
      I = LOW
      J = HIGH
      PIVOT = IDX((LOW + HIGH) / 2)
40    IF (LESS(IDX(I), PIVOT)) THEN
        I = I + 1
        GO TO 40
      END IF
50    IF (LESS(PIVOT, IDX(J))) THEN
        J = J - 1
        GO TO 50
      END IF
      IF (I .LE. J) THEN
        T = IDX(I)
        IDX(I) = IDX(J)
        IDX(J) = T
        I = I + 1
        J = J - 1
      END IF
      IF (I .LE. J) GO TO 40
C     the larger part waits, so the stack stays small
      TOP = TOP + 1
      IF (J - LOW .GT. HIGH - I) THEN
        STACK(1, TOP) = LOW
        STACK(2, TOP) = J
        LOW = I
      ELSE
        STACK(1, TOP) = I
        STACK(2, TOP) = HIGH
        HIGH = J
      END IF
      GO TO 30
      END
