      FUNCTION SUB1(A, B, C, D)
      IMPLICIT NONE
      INTEGER*4 A, B, C, D
      LOGICAL SUB1
      SUB1 = A .EQ. B .AND. .NOT. C .EQ. D .OR. D .GT. 0

      RETURN
      END
